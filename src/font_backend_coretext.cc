#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "font_backend.hh"
#if !defined(SLEET_HAVE_FONTCONFIG) && defined(__APPLE__)
#    include <cctype>
#    include <cstring>
#    include <fstream>

#    include <CoreFoundation/CoreFoundation.h>
#    include <CoreText/CoreText.h>

namespace sleet::font_backend
{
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
}
#endif
