#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "font_backend.hh"

#if defined(SLEET_HAVE_FONTCONFIG)
#    include <fontconfig/fontconfig.h>
#elif defined(__APPLE__)
#    include <cctype>
#    include <cstring>
#    include <fstream>

#    include <CoreFoundation/CoreFoundation.h>
#    include <CoreText/CoreText.h>
#elif defined(_WIN32)
#    define WIN32_LEAN_AND_MEAN
#    include <mutex>

#    include <dwrite_2.h>
#    include <windows.h>
#endif


namespace sleet::font_backend
{
#if defined(SLEET_HAVE_FONTCONFIG)
    namespace
    {
        auto initialize() noexcept -> bool
        {
            static const auto initialized = [] { return FcInit() != FcFalse; }();
            return initialized;
        }


        [[nodiscard]]
        auto fc_weight(int weight) noexcept -> int
        {
            if (weight <= 150) return FC_WEIGHT_THIN;
            if (weight <= 250) return FC_WEIGHT_EXTRALIGHT;
            if (weight <= 350) return FC_WEIGHT_LIGHT;
            if (weight <= 450) return FC_WEIGHT_REGULAR;
            if (weight <= 550) return FC_WEIGHT_MEDIUM;
            if (weight <= 650) return FC_WEIGHT_SEMIBOLD;
            if (weight <= 750) return FC_WEIGHT_BOLD;
            if (weight <= 850) return FC_WEIGHT_EXTRABOLD;
            return FC_WEIGHT_BLACK;
        }


        [[nodiscard]]
        auto fc_family(const std::string &family) -> std::string
        {
            if (family.empty() or family == "system-ui" or family == "ui-sans-serif"
                or family == "sans-serif")
                return "sans-serif";
            if (family == "monospace" or family == "ui-monospace") return "monospace";
            if (family == "serif") return "serif";
            return family;
        }


        [[nodiscard]]
        auto create_pattern(const query &value, std::span<const std::uint32_t> code_points)
            -> FcPattern *
        {
            auto *pattern = FcPatternCreate();
            if (pattern == nullptr) return nullptr;

            if (code_points.empty())
            {
                const auto family = fc_family(value.family);
                FcPatternAddString(pattern, FC_FAMILY,
                                   reinterpret_cast<const FcChar8 *>(family.c_str()));
            }
            else
            {
                auto *charset = FcCharSetCreate();
                if (charset == nullptr)
                {
                    FcPatternDestroy(pattern);
                    return nullptr;
                }

                for (const auto code_point : code_points)
                    if (code_point <= 0x10FFFFU) FcCharSetAddChar(charset, code_point);

                FcPatternAddCharSet(pattern, FC_CHARSET, charset);
                FcCharSetDestroy(charset);
            }

            FcPatternAddInteger(pattern, FC_WEIGHT, fc_weight(value.weight));
            FcPatternAddInteger(pattern, FC_SLANT, value.italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
            FcPatternAddBool(pattern, FC_OUTLINE, FcTrue);
            FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
            FcDefaultSubstitute(pattern);
            return pattern;
        }


        [[nodiscard]]
        auto match_pattern(FcPattern *pattern, const query &value) -> std::optional<match>
        {
            auto  result  = FcResultNoMatch;
            auto *matched = FcFontMatch(nullptr, pattern, &result);
            if (matched == nullptr) return std::nullopt;

            struct guard
            {
                FcPattern *pattern;
                ~guard() { FcPatternDestroy(pattern); }
            } const cleanup { matched };

            FcChar8 *file = nullptr;
            if (FcPatternGetString(matched, FC_FILE, 0, &file) != FcResultMatch or file == nullptr)
                return std::nullopt;

            auto index         = 0;
            auto actual_weight = static_cast<int>(FC_WEIGHT_REGULAR);
            auto actual_slant  = static_cast<int>(FC_SLANT_ROMAN);
            FcPatternGetInteger(matched, FC_INDEX, 0, &index);
            FcPatternGetInteger(matched, FC_WEIGHT, 0, &actual_weight);
            FcPatternGetInteger(matched, FC_SLANT, 0, &actual_slant);

            const auto requested_weight = fc_weight(value.weight);

            return match {
                .path             = reinterpret_cast<const char *>(file),
                .index            = index,
                .synthetic_bold   = value.weight >= 600 and actual_weight + 30 < requested_weight,
                .synthetic_italic = value.italic and actual_slant == FC_SLANT_ROMAN,
            };
        }
    }


    auto available() noexcept -> bool { return initialize(); }


    auto resolve(const query &value) -> std::optional<match>
    {
        if (!initialize()) return std::nullopt;

        auto *pattern = create_pattern(value, {});
        if (pattern == nullptr) return std::nullopt;

        auto result = match_pattern(pattern, value);
        FcPatternDestroy(pattern);
        return result;
    }


    auto resolve_for_text(const query &value, std::span<const std::uint32_t> code_points)
        -> std::optional<match>
    {
        if (!initialize() or code_points.empty()) return std::nullopt;

        auto *pattern = create_pattern(value, code_points);
        if (pattern == nullptr) return std::nullopt;

        auto result = match_pattern(pattern, value);
        FcPatternDestroy(pattern);
        return result;
    }
#elif defined(__APPLE__)
    namespace
    {
        template <typename T>
        class cf_ptr
        {
        public:
            cf_ptr() = default;
            explicit cf_ptr(T value) noexcept : m_value { value } {}
            ~cf_ptr() { reset(); }

            cf_ptr(const cf_ptr &)            = delete;
            cf_ptr &operator=(const cf_ptr &) = delete;

            cf_ptr(cf_ptr &&other) noexcept : m_value { other.m_value } { other.m_value = nullptr; }

            auto operator=(cf_ptr &&other) noexcept -> cf_ptr &
            {
                if (this != &other)
                {
                    reset();
                    m_value       = other.m_value;
                    other.m_value = nullptr;
                }
                return *this;
            }

            [[nodiscard]] auto get() const noexcept -> T { return m_value; }

            [[nodiscard]] auto release() noexcept -> T
            {
                auto value = m_value;
                m_value    = nullptr;
                return value;
            }

            void reset(T value = nullptr) noexcept
            {
                if (m_value != nullptr) CFRelease(m_value);
                m_value = value;
            }

            explicit operator bool() const noexcept { return m_value != nullptr; }

        private:
            T m_value = nullptr;
        };


        [[nodiscard]]
        auto to_utf8(CFStringRef text) -> std::string
        {
            if (text == nullptr) return {};

            const auto length = CFStringGetLength(text);
            const auto capacity
                = CFStringGetMaximumSizeForEncoding(length, kCFStringEncodingUTF8) + 1;
            auto result = std::string(static_cast<std::size_t>(capacity), '\0');

            if (!CFStringGetCString(text, result.data(), capacity, kCFStringEncodingUTF8))
                return {};

            result.resize(std::strlen(result.c_str()));
            return result;
        }


        [[nodiscard]]
        auto make_cf_string(std::string_view text) -> cf_ptr<CFStringRef>
        {
            return cf_ptr<CFStringRef> { CFStringCreateWithBytes(
                kCFAllocatorDefault, reinterpret_cast<const UInt8 *>(text.data()),
                static_cast<CFIndex>(text.size()), kCFStringEncodingUTF8, false) };
        }


        [[nodiscard]]
        auto ct_weight(int weight) noexcept -> double
        { return std::clamp((static_cast<double>(weight) - 400.0) / 500.0, -1.0, 1.0); }


        [[nodiscard]]
        auto generic_family(std::string_view family) -> std::string_view
        {
            if (family.empty() or family == "system-ui" or family == "ui-sans-serif")
                return ".AppleSystemUIFont";
            if (family == "sans-serif") return "Helvetica";
            if (family == "serif") return "Times New Roman";
            if (family == "monospace" or family == "ui-monospace") return "Menlo";
            return family;
        }


        [[nodiscard]]
        auto create_ui_font(const query &value) -> cf_ptr<CTFontRef>
        {
            auto font = cf_ptr<CTFontRef> { CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, 16.0,
                                                                          nullptr) };
            if (!font or (value.weight < 600 and !value.italic)) return font;

            auto descriptor = cf_ptr<CTFontDescriptorRef> { CTFontCopyFontDescriptor(font.get()) };
            if (!descriptor) return font;

            CTFontSymbolicTraits traits = 0;
            if (value.weight >= 600) traits |= kCTFontTraitBold;
            if (value.italic) traits |= kCTFontTraitItalic;

            auto styled = cf_ptr<CTFontDescriptorRef> {
                CTFontDescriptorCreateCopyWithSymbolicTraits(descriptor.get(), traits, traits)
            };
            if (!styled) return font;

            auto styled_font
                = cf_ptr<CTFontRef> { CTFontCreateWithFontDescriptor(styled.get(), 16.0, nullptr) };
            return styled_font ? std::move(styled_font) : std::move(font);
        }


        [[nodiscard]]
        auto create_font(const query &value) -> cf_ptr<CTFontRef>
        {
            if (value.family.empty() or value.family == "system-ui"
                or value.family == "ui-sans-serif")
                return create_ui_font(value);

            const auto family_name = generic_family(value.family);
            auto       family      = make_cf_string(family_name);
            if (!family) return {};

            auto attributes = cf_ptr<CFMutableDictionaryRef> { CFDictionaryCreateMutable(
                kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                &kCFTypeDictionaryValueCallBacks) };
            if (!attributes) return {};
            CFDictionaryAddValue(attributes.get(), kCTFontFamilyNameAttribute, family.get());

            auto traits = cf_ptr<CFMutableDictionaryRef> { CFDictionaryCreateMutable(
                kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                &kCFTypeDictionaryValueCallBacks) };
            if (traits)
            {
                const auto weight_value  = ct_weight(value.weight);
                auto       weight_number = cf_ptr<CFNumberRef> { CFNumberCreate(
                    kCFAllocatorDefault, kCFNumberDoubleType, &weight_value) };
                if (weight_number)
                    CFDictionaryAddValue(traits.get(), kCTFontWeightTrait, weight_number.get());

                const auto slant_value  = value.italic ? 1.0 : 0.0;
                auto       slant_number = cf_ptr<CFNumberRef> { CFNumberCreate(
                    kCFAllocatorDefault, kCFNumberDoubleType, &slant_value) };
                if (slant_number)
                    CFDictionaryAddValue(traits.get(), kCTFontSlantTrait, slant_number.get());

                CFDictionaryAddValue(attributes.get(), kCTFontTraitsAttribute, traits.get());
            }

            auto descriptor = cf_ptr<CTFontDescriptorRef> { CTFontDescriptorCreateWithAttributes(
                attributes.get()) };
            if (!descriptor) return {};

            auto font = cf_ptr<CTFontRef> { CTFontCreateWithFontDescriptor(descriptor.get(), 16.0,
                                                                           nullptr) };
            if (font) return font;

            return cf_ptr<CTFontRef> { CTFontCreateWithName(family.get(), 16.0, nullptr) };
        }


        [[nodiscard]]
        auto read_u16(const std::vector<std::uint8_t> &data, std::size_t offset) noexcept
            -> std::uint16_t
        {
            if (offset + 2 > data.size()) return 0;
            return static_cast<std::uint16_t>((data[offset] << 8U) | data[offset + 1]);
        }


        [[nodiscard]]
        auto read_u32(const std::vector<std::uint8_t> &data, std::size_t offset) noexcept
            -> std::uint32_t
        {
            if (offset + 4 > data.size()) return 0;
            return (static_cast<std::uint32_t>(data[offset]) << 24U)
                 | (static_cast<std::uint32_t>(data[offset + 1]) << 16U)
                 | (static_cast<std::uint32_t>(data[offset + 2]) << 8U)
                 | static_cast<std::uint32_t>(data[offset + 3]);
        }


        [[nodiscard]]
        auto read_file(const std::string &path) -> std::vector<std::uint8_t>
        {
            auto stream = std::ifstream { path, std::ios::binary };
            if (!stream) return {};

            stream.seekg(0, std::ios::end);
            const auto end = stream.tellg();
            if (end <= 0) return {};

            stream.seekg(0, std::ios::beg);
            auto data = std::vector<std::uint8_t>(static_cast<std::size_t>(end));
            stream.read(reinterpret_cast<char *>(data.data()), end);
            if (!stream) return {};
            return data;
        }


        [[nodiscard]]
        auto has_extension(std::string_view path, std::string_view extension) -> bool
        {
            if (path.size() < extension.size()) return false;

            auto suffix = std::string { path.substr(path.size() - extension.size()) };
            for (auto &value : suffix)
                value = static_cast<char>(std::tolower(static_cast<unsigned char>(value)));
            return suffix == extension;
        }


        [[nodiscard]]
        auto collection_index(const std::string &path, std::string_view postscript_name) -> int
        {
            const auto data = read_file(path);
            if (data.size() < 12) return 0;
            if (data[0] != 't' or data[1] != 't' or data[2] != 'c' or data[3] != 'f') return 0;

            const auto count = read_u32(data, 8);
            if (count == 0 or count > 1024) return 0;

            for (std::uint32_t face = 0; face < count; face++)
            {
                const auto face_offset = read_u32(data, 12 + static_cast<std::size_t>(face) * 4);
                if (face_offset == 0 or face_offset + 12 > data.size()) continue;

                const auto table_count = read_u16(data, face_offset + 4);
                auto       name_offset = std::size_t { 0 };
                auto       name_length = std::size_t { 0 };

                for (std::uint16_t table = 0; table < table_count; table++)
                {
                    const auto record = static_cast<std::size_t>(face_offset) + 12
                                      + static_cast<std::size_t>(table) * 16;
                    if (record + 16 > data.size()) break;

                    if (data[record] == 'n' and data[record + 1] == 'a' and data[record + 2] == 'm'
                        and data[record + 3] == 'e')
                    {
                        name_offset = read_u32(data, record + 8);
                        name_length = read_u32(data, record + 12);
                        break;
                    }
                }

                if (name_offset == 0 or name_length < 6 or name_offset + name_length > data.size())
                    continue;

                const auto names         = read_u16(data, name_offset + 2);
                const auto string_offset = read_u16(data, name_offset + 4);

                for (std::uint16_t entry = 0; entry < names; entry++)
                {
                    const auto record = name_offset + 6 + static_cast<std::size_t>(entry) * 12;
                    if (record + 12 > name_offset + name_length) break;

                    const auto platform = read_u16(data, record);
                    const auto encoding = read_u16(data, record + 2);
                    const auto name_id  = read_u16(data, record + 6);
                    const auto length   = read_u16(data, record + 8);
                    const auto offset   = read_u16(data, record + 10);
                    if (name_id != 6) continue;

                    const auto start = name_offset + string_offset + offset;
                    if (start + length > name_offset + name_length) continue;

                    auto name = std::string {};
                    name.reserve(length);

                    if (platform == 3 and (encoding == 0 or encoding == 1 or encoding == 10))
                    {
                        for (std::size_t byte = 0; byte + 1 < length; byte += 2)
                        {
                            const auto unit = static_cast<std::uint16_t>((data[start + byte] << 8U)
                                                                         | data[start + byte + 1]);
                            name.push_back(unit < 0x80 ? static_cast<char>(unit) : '?');
                        }
                    }
                    else
                    {
                        for (std::size_t byte = 0; byte < length; byte++)
                            name.push_back(static_cast<char>(data[start + byte]));
                    }

                    if (name == postscript_name) return static_cast<int>(face);
                }
            }

            return 0;
        }


        [[nodiscard]]
        auto match_from_font(CTFontRef font, const query &value) -> std::optional<match>
        {
            if (font == nullptr) return std::nullopt;

            auto descriptor = cf_ptr<CTFontDescriptorRef> { CTFontCopyFontDescriptor(font) };
            if (!descriptor) return std::nullopt;

            auto url = cf_ptr<CFURLRef> { static_cast<CFURLRef>(
                CTFontDescriptorCopyAttribute(descriptor.get(), kCTFontURLAttribute)) };
            if (!url) return std::nullopt;

            auto path
                = cf_ptr<CFStringRef> { CFURLCopyFileSystemPath(url.get(), kCFURLPOSIXPathStyle) };
            if (!path) return std::nullopt;

            auto result = match {
                .path             = to_utf8(path.get()),
                .index            = 0,
                .synthetic_bold   = false,
                .synthetic_italic = false,
            };
            if (result.path.empty()) return std::nullopt;

            const auto traits       = CTFontGetSymbolicTraits(font);
            result.synthetic_bold   = value.weight >= 600 and (traits & kCTFontTraitBold) == 0;
            result.synthetic_italic = value.italic and (traits & kCTFontTraitItalic) == 0;

            if (has_extension(result.path, ".ttc") or has_extension(result.path, ".otc"))
            {
                auto       postscript = cf_ptr<CFStringRef> { CTFontCopyPostScriptName(font) };
                const auto name       = to_utf8(postscript.get());
                if (!name.empty()) result.index = collection_index(result.path, name);
            }

            return result;
        }


        void append_utf8(std::string &text, std::uint32_t code_point)
        {
            if (code_point <= 0x7FU)
                text.push_back(static_cast<char>(code_point));
            else if (code_point <= 0x7FFU)
            {
                text.push_back(static_cast<char>(0xC0U | (code_point >> 6U)));
                text.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
            }
            else if (code_point <= 0xFFFFU)
            {
                text.push_back(static_cast<char>(0xE0U | (code_point >> 12U)));
                text.push_back(static_cast<char>(0x80U | ((code_point >> 6U) & 0x3FU)));
                text.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
            }
            else
            {
                text.push_back(static_cast<char>(0xF0U | (code_point >> 18U)));
                text.push_back(static_cast<char>(0x80U | ((code_point >> 12U) & 0x3FU)));
                text.push_back(static_cast<char>(0x80U | ((code_point >> 6U) & 0x3FU)));
                text.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
            }
        }
    }


    auto available() noexcept -> bool { return true; }


    auto resolve(const query &value) -> std::optional<match>
    {
        auto font = create_font(value);
        if (!font) return std::nullopt;
        return match_from_font(font.get(), value);
    }


    auto resolve_for_text(const query &value, std::span<const std::uint32_t> code_points)
        -> std::optional<match>
    {
        if (code_points.empty()) return std::nullopt;

        auto base = create_font(value);
        if (!base) return std::nullopt;

        auto text = std::string {};
        text.reserve(code_points.size() * 2);
        for (const auto code_point : code_points) append_utf8(text, code_point);

        auto string = make_cf_string(text);
        if (!string) return std::nullopt;

        auto fallback = cf_ptr<CTFontRef> { CTFontCreateForString(
            base.get(), string.get(), CFRangeMake(0, CFStringGetLength(string.get()))) };
        if (!fallback) return std::nullopt;

        return match_from_font(fallback.get(), value);
    }
#elif defined(_WIN32)
    namespace
    {
        template <typename T>
        class com_ptr
        {
        public:
            com_ptr() = default;
            ~com_ptr() { reset(); }

            com_ptr(const com_ptr &)            = delete;
            com_ptr &operator=(const com_ptr &) = delete;

            com_ptr(com_ptr &&other) noexcept : m_ptr { other.m_ptr } { other.m_ptr = nullptr; }

            auto operator=(com_ptr &&other) noexcept -> com_ptr &
            {
                if (this != &other)
                {
                    reset();
                    m_ptr       = other.m_ptr;
                    other.m_ptr = nullptr;
                }
                return *this;
            }

            [[nodiscard]] auto get() const noexcept -> T * { return m_ptr; }

            [[nodiscard]] auto put() noexcept -> T **
            {
                reset();
                return &m_ptr;
            }

            [[nodiscard]] auto operator->() const noexcept -> T * { return m_ptr; }
            explicit           operator bool() const noexcept { return m_ptr != nullptr; }

            void reset() noexcept
            {
                if (m_ptr != nullptr) m_ptr->Release();
                m_ptr = nullptr;
            }

        private:
            T *m_ptr = nullptr;
        };


        [[nodiscard]]
        auto to_wide(std::string_view text) -> std::wstring
        {
            if (text.empty()) return {};

            const auto length = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                                    static_cast<int>(text.size()), nullptr, 0);
            if (length <= 0) return {};

            auto result = std::wstring(static_cast<std::size_t>(length), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                result.data(), length);
            return result;
        }


        [[nodiscard]]
        auto to_utf8(std::wstring_view text) -> std::string
        {
            if (text.empty()) return {};

            const auto length
                = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                      nullptr, 0, nullptr, nullptr);
            if (length <= 0) return {};

            auto result = std::string(static_cast<std::size_t>(length), '\0');
            WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                result.data(), length, nullptr, nullptr);
            return result;
        }


        [[nodiscard]]
        auto dwrite_weight(int weight) noexcept -> DWRITE_FONT_WEIGHT
        {
            if (weight <= 150) return DWRITE_FONT_WEIGHT_THIN;
            if (weight <= 250) return DWRITE_FONT_WEIGHT_EXTRA_LIGHT;
            if (weight <= 350) return DWRITE_FONT_WEIGHT_LIGHT;
            if (weight <= 450) return DWRITE_FONT_WEIGHT_NORMAL;
            if (weight <= 550) return DWRITE_FONT_WEIGHT_MEDIUM;
            if (weight <= 650) return DWRITE_FONT_WEIGHT_SEMI_BOLD;
            if (weight <= 750) return DWRITE_FONT_WEIGHT_BOLD;
            if (weight <= 850) return DWRITE_FONT_WEIGHT_EXTRA_BOLD;
            return DWRITE_FONT_WEIGHT_BLACK;
        }


        [[nodiscard]]
        auto fallback_family(std::string_view family) noexcept -> const wchar_t *
        {
            if (family.empty() or family == "system-ui" or family == "ui-sans-serif"
                or family == "sans-serif")
                return L"Segoe UI";
            if (family == "monospace" or family == "ui-monospace") return L"Consolas";
            if (family == "serif") return L"Times New Roman";
            return nullptr;
        }


        [[nodiscard]]
        auto factory() -> IDWriteFactory *
        {
            static IDWriteFactory *instance = nullptr;
            static std::once_flag  once;

            std::call_once(once,
                           []
                           {
                               IDWriteFactory *created = nullptr;
                               if (SUCCEEDED(DWriteCreateFactory(
                                       DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                       reinterpret_cast<IUnknown **>(&created))))
                                   instance = created;
                           });

            return instance;
        }


        [[nodiscard]]
        auto collection(IDWriteFactory *write_factory) -> IDWriteFontCollection *
        {
            static IDWriteFontCollection *instance = nullptr;
            static std::once_flag         once;

            std::call_once(
                once,
                [write_factory]
                {
                    IDWriteFontCollection *created = nullptr;
                    if (SUCCEEDED(write_factory->GetSystemFontCollection(&created, FALSE)))
                        instance = created;
                });

            return instance;
        }


        [[nodiscard]]
        auto find_family(IDWriteFontCollection *font_collection, std::string_view family)
            -> std::optional<UINT32>
        {
            UINT32 index  = 0;
            BOOL   exists = FALSE;

            if (!family.empty())
            {
                const auto wide = to_wide(family);
                if (!wide.empty())
                {
                    font_collection->FindFamilyName(wide.c_str(), &index, &exists);
                    if (exists) return index;
                }
            }

            if (const auto *fallback = fallback_family(family); fallback != nullptr)
            {
                font_collection->FindFamilyName(fallback, &index, &exists);
                if (exists) return index;
            }

            // Match the other backends, which substitute a default face when a
            // requested family is not installed instead of failing the frame.
            font_collection->FindFamilyName(L"Segoe UI", &index, &exists);
            if (exists) return index;

            return std::nullopt;
        }


        [[nodiscard]]
        auto match_from_face(IDWriteFontFace *face, IDWriteFont *font, const query &value)
            -> std::optional<match>
        {
            if (face == nullptr) return std::nullopt;

            UINT32 file_count = 0;
            if (FAILED(face->GetFiles(&file_count, nullptr)) or file_count == 0)
                return std::nullopt;

            auto files = std::vector<IDWriteFontFile *>(file_count, nullptr);
            if (FAILED(face->GetFiles(&file_count, files.data()))) return std::nullopt;

            auto path = std::string {};
            for (auto *file : files)
            {
                if (file == nullptr or !path.empty()) continue;

                com_ptr<IDWriteFontFileLoader> loader;
                if (FAILED(file->GetLoader(loader.put()))) continue;

                com_ptr<IDWriteLocalFontFileLoader> local;
                if (FAILED(loader->QueryInterface(__uuidof(IDWriteLocalFontFileLoader),
                                                  reinterpret_cast<void **>(local.put()))))
                    continue;

                const void *key      = nullptr;
                UINT32      key_size = 0;
                if (FAILED(file->GetReferenceKey(&key, &key_size))) continue;

                UINT32 length = 0;
                if (FAILED(local->GetFilePathLengthFromKey(key, key_size, &length))) continue;

                auto wide = std::wstring(static_cast<std::size_t>(length) + 1, L'\0');
                if (FAILED(local->GetFilePathFromKey(key, key_size, wide.data(), length + 1)))
                    continue;

                wide.resize(length);
                path = to_utf8(wide);
            }

            for (auto *file : files)
                if (file != nullptr) file->Release();

            if (path.empty()) return std::nullopt;

            auto result = match {
                .path             = std::move(path),
                .index            = static_cast<int>(face->GetIndex()),
                .synthetic_bold   = false,
                .synthetic_italic = false,
            };

            if (font != nullptr)
            {
                result.synthetic_bold
                    = value.weight >= 600 and font->GetWeight() < DWRITE_FONT_WEIGHT_SEMI_BOLD;
                result.synthetic_italic
                    = value.italic and font->GetStyle() == DWRITE_FONT_STYLE_NORMAL;
            }

            const auto simulations = face->GetSimulations();
            result.synthetic_bold
                = result.synthetic_bold or (simulations & DWRITE_FONT_SIMULATIONS_BOLD) != 0;
            result.synthetic_italic
                = result.synthetic_italic or (simulations & DWRITE_FONT_SIMULATIONS_OBLIQUE) != 0;

            return result;
        }


        class analysis_source final : public IDWriteTextAnalysisSource
        {
        public:
            analysis_source(const wchar_t *text, UINT32 length) noexcept
                : m_text { text }, m_length { length }
            {
            }


            HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **object) override
            {
                if (object == nullptr) return E_INVALIDARG;
                if (riid == __uuidof(IUnknown) or riid == __uuidof(IDWriteTextAnalysisSource))
                {
                    *object = static_cast<IDWriteTextAnalysisSource *>(this);
                    return S_OK;
                }

                *object = nullptr;
                return E_NOINTERFACE;
            }


            ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
            ULONG STDMETHODCALLTYPE Release() override { return 1; }


            HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32        position,
                                                        const WCHAR **text,
                                                        UINT32       *length) override
            {
                if (text == nullptr or length == nullptr or position > m_length)
                    return E_INVALIDARG;

                *text   = m_text + position;
                *length = m_length - position;
                return S_OK;
            }


            HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32        position,
                                                            const WCHAR **text,
                                                            UINT32       *length) override
            {
                if (text == nullptr or length == nullptr or position > m_length)
                    return E_INVALIDARG;

                if (position == 0)
                {
                    *text   = nullptr;
                    *length = 0;
                    return S_OK;
                }

                *text   = m_text;
                *length = position;
                return S_OK;
            }


            DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override
            { return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT; }


            HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32        position,
                                                    UINT32       *length,
                                                    const WCHAR **locale) override
            {
                if (length == nullptr or locale == nullptr or position > m_length)
                    return E_INVALIDARG;

                *length = m_length - position;
                *locale = L"en-us";
                return S_OK;
            }


            HRESULT STDMETHODCALLTYPE GetNumberSubstitution(
                UINT32 position, UINT32 *length, IDWriteNumberSubstitution **substitution) override
            {
                if (length == nullptr or substitution == nullptr or position > m_length)
                    return E_INVALIDARG;

                *length       = m_length - position;
                *substitution = nullptr;
                return S_OK;
            }

        private:
            const wchar_t *m_text;
            UINT32         m_length;
        };


        [[nodiscard]]
        auto base_family(std::string_view family) -> std::wstring
        {
            if (const auto *fallback = fallback_family(family); fallback != nullptr)
                return fallback;
            return to_wide(family);
        }
    }


    auto available() noexcept -> bool { return factory() != nullptr; }


    auto resolve(const query &value) -> std::optional<match>
    {
        auto *write_factory = factory();
        if (write_factory == nullptr) return std::nullopt;

        auto *font_collection = collection(write_factory);
        if (font_collection == nullptr) return std::nullopt;

        const auto family_index = find_family(font_collection, value.family);
        if (!family_index) return std::nullopt;

        com_ptr<IDWriteFontFamily> family;
        if (FAILED(font_collection->GetFontFamily(*family_index, family.put())))
            return std::nullopt;

        com_ptr<IDWriteFont> font;
        if (FAILED(family->GetFirstMatchingFont(
                dwrite_weight(value.weight), DWRITE_FONT_STRETCH_NORMAL,
                value.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL, font.put())))
            return std::nullopt;

        com_ptr<IDWriteFontFace> face;
        if (FAILED(font->CreateFontFace(face.put()))) return std::nullopt;

        return match_from_face(face.get(), font.get(), value);
    }


    auto resolve_for_text(const query &value, std::span<const std::uint32_t> code_points)
        -> std::optional<match>
    {
        if (code_points.empty()) return std::nullopt;

        auto *write_factory = factory();
        if (write_factory == nullptr) return std::nullopt;

        com_ptr<IDWriteFactory2> factory2;
        if (FAILED(write_factory->QueryInterface(__uuidof(IDWriteFactory2),
                                                 reinterpret_cast<void **>(factory2.put()))))
            return std::nullopt;

        com_ptr<IDWriteFontFallback> fallback;
        if (FAILED(factory2->GetSystemFontFallback(fallback.put()))) return std::nullopt;

        auto *font_collection = collection(write_factory);
        if (font_collection == nullptr) return std::nullopt;

        auto text = std::wstring {};
        text.reserve(code_points.size());
        for (const auto code_point : code_points)
        {
            if (code_point <= 0xFFFFU)
                text.push_back(static_cast<wchar_t>(code_point));
            else
            {
                const auto value32 = code_point - 0x10000U;
                text.push_back(static_cast<wchar_t>(0xD800U + (value32 >> 10U)));
                text.push_back(static_cast<wchar_t>(0xDC00U + (value32 & 0x3FFU)));
            }
        }

        const auto family = base_family(value.family);
        auto       source = analysis_source { text.data(), static_cast<UINT32>(text.size()) };

        UINT32                   mapped_length = 0;
        com_ptr<IDWriteFont>     mapped_font;
        com_ptr<IDWriteFontFace> mapped_face;

        if (FAILED(fallback->MapCharacters(
                &source, 0, static_cast<UINT32>(text.size()),
                family.empty() ? nullptr : family.c_str(), font_collection,
                dwrite_weight(value.weight),
                value.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_NORMAL, &mapped_length, mapped_font.put(), mapped_face.put())))
            return std::nullopt;

        if (mapped_face) return match_from_face(mapped_face.get(), mapped_font.get(), value);

        if (mapped_font)
        {
            com_ptr<IDWriteFontFace> created;
            if (SUCCEEDED(mapped_font->CreateFontFace(created.put())))
                return match_from_face(created.get(), mapped_font.get(), value);
        }

        return std::nullopt;
    }
#else
    auto available() noexcept -> bool { return false; }


    auto resolve(const query &) -> std::optional<match> { return std::nullopt; }


    auto resolve_for_text(const query &, std::span<const std::uint32_t>) -> std::optional<match>
    { return std::nullopt; }
#endif
}
