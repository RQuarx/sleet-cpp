#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "font_backend.hh"
#if !defined(SLEET_HAVE_FONTCONFIG) && !defined(__APPLE__) && defined(_WIN32)
#    define WIN32_LEAN_AND_MEAN
#    include <mutex>

#    include <dwrite_2.h>
#    include <windows.h>

namespace sleet::font_backend
{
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
}
#endif
