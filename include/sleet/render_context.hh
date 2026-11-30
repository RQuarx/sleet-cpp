#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <SDL3/SDL_render.h>

#include "sleet/math/vec2.hh"
#include "sleet/widget/control.hh"
#include "sleet/widget/layout.hh"
#include "sleet/widget/scroll.hh"
#include "sleet/widget/theme.hh"


namespace sleet
{
    /// The eased interaction state of one widget. Values are in \c [0, 1].
    /// The runtime updates these while transitions are in flight.
    struct interaction_progress
    {
        float hover = 0.F;
        float press = 0.F;
        float focus = 0.F;
    };


    /// One transient notification drawn in the bottom-right corner.
    struct toast_message
    {
        std::string text;
        float       opacity = 1.F;

        /// Additional downward offset in logical pixels, used for slide-in.
        float offset = 0.F;
    };


    /// Diagnostic state for the built-in widget inspector.
    struct inspector_state
    {
        /// Whether the panel and page overlays are active for this frame.
        bool enabled = false;

        /// The widget under the pointer, or \c std::nullopt when the pointer is
        /// outside the window.
        std::optional<widget::widget_id> hovered;
    };


    /// One laid-out line of text. Offsets are byte positions in the source,
    /// and the end excludes the line break.
    struct text_line
    {
        std::size_t begin = 0;
        std::size_t end   = 0;
        float       width = 0.F;
    };


    /// Owns the SDL renderer resources needed to draw a finalized widget tree:
    /// fonts, the text texture cache, and the active theme.
    ///
    /// The constructor throws \c kei::error if the renderer is invalid or no
    /// font is available. Rendering reports failures through \c kei::result
    /// instead of throwing.
    class render_context
    {
    public:
        render_context(SDL_Renderer *renderer, widget::theme theme);
        ~render_context();

        render_context(const render_context &)            = delete;
        render_context &operator=(const render_context &) = delete;
        render_context(render_context &&) noexcept;
        render_context &operator=(render_context &&) noexcept;


        [[nodiscard]]
        auto measure_text(std::string_view         text,
                          const widget::font_spec &font,
                          std::optional<float>     width_limit,
                          widget::text_wrap_mode   wrap = widget::text_wrap_mode::wrap)
            -> kei::result<math::vec2>;

        /// Returns the height of one line in \p font, in logical points.
        /// \param font The font to measure.
        /// \return The line height, or an error when the font is unavailable.
        [[nodiscard]]
        auto line_height(const widget::font_spec &font) -> kei::result<float>;

        /// Lays text out into visual lines using the same wrapping the
        /// renderer uses. Useful for mapping caret offsets to lines and back.
        /// \param text The text to lay out.
        /// \param font The font used for measurement.
        /// \param width_limit The content width, or \c std::nullopt to disable
        /// wrapping.
        /// \param wrap The wrapping mode.
        /// \return One entry per visual line. Empty text yields one empty line,
        /// and a trailing newline yields an empty final line.
        [[nodiscard]]
        auto measure_lines(std::string_view         text,
                           const widget::font_spec &font,
                           std::optional<float>     width_limit,
                           widget::text_wrap_mode   wrap = widget::text_wrap_mode::wrap)
            -> kei::result<std::vector<text_line>>;

        /// Draws a laid-out widget tree. When the inspector is enabled, the
        /// tree must include the panel returned by \c inspector_panel_node();
        /// this method only paints outlines and the panel that was laid out.
        [[nodiscard]]
        auto render(const widget::node_data &root, const widget::layout_result &layout)
            -> kei::result<>;

        /// Replaces the theme and clears cached fonts and textures.
        /// \param theme The new theme to install.
        /// \throws kei::error if the new body font cannot be opened, after
        /// restoring the previous theme.
        void set_theme(widget::theme theme);
        void set_hovered(std::optional<widget::widget_id> id) noexcept;
        void set_pressed(std::optional<widget::widget_id> id) noexcept;

        /// Sets eased interaction progress per widget. When set, the renderer
        /// blends hover, press, and focus feedback by these amounts instead of
        /// switching instantly.
        void set_interaction_progress(
            std::unordered_map<widget::widget_id, interaction_progress> progress) noexcept;

        /// Sets the scroll state used to draw scrollbars for scrollable nodes.
        void set_scroll_metrics(
            std::unordered_map<widget::widget_id, widget::scroll_metrics> metrics) noexcept;

        /// Shows a tooltip bubble below \p anchor. An empty text clears it.
        void set_tooltip(std::string text, math::rect anchor);
        void clear_tooltip() noexcept;

        /// Sets the transient notifications painted above everything else.
        void set_toasts(std::vector<toast_message> toasts);

        /// Enables or disables the widget inspector sidebar.
        /// \param state The inspector state, including the hovered widget.
        void set_inspector(inspector_state state) noexcept;

        /// Returns the node pinned in the inspector tree, if any.
        [[nodiscard]]
        auto inspector_selected() const noexcept -> std::optional<widget::widget_id>;

        /// Returns whether the inspector currently owns keyboard navigation.
        [[nodiscard]]
        auto inspector_has_keyboard_focus() const noexcept -> bool;

        /// Returns the inspector panel rectangle from the last frame.
        [[nodiscard]]
        auto inspector_panel_rect() const noexcept -> std::optional<math::rect>;

        /// Returns the scrollable tree rectangle from the last frame.
        [[nodiscard]]
        auto inspector_tree_rect() const noexcept -> std::optional<math::rect>;

        /// Returns the docked width the inspector requests, or zero when the
        /// viewport is too small to host it.
        [[nodiscard]]
        auto inspector_panel_width() const noexcept -> float;

        /// Builds the inspector panel as a normal widget subtree. The caller
        /// docks it beside the page, typically inside a \c bar.
        /// \param page_root The finalized page tree to inspect.
        /// \param previous_layout The previous frame's layout, used for the
        /// rectangle details. May be null on the first frame.
        /// \return The panel subtree, or \c std::nullopt when the inspector is
        /// disabled or the viewport is too small.
        [[nodiscard]]
        auto inspector_panel_node(const widget::node_data     &page_root,
                                  const widget::layout_result *previous_layout = nullptr)
            -> std::optional<widget::node_data>;

        /// Returns whether a point is inside the inspector panel.
        [[nodiscard]]
        auto inspector_contains(float x, float y) const noexcept -> bool;

        /// Updates the tree row under the pointer.
        /// \return Whether the inspector consumed the pointer.
        auto inspector_pointer_move(float x, float y) -> bool;

        /// Selects or toggles a tree row.
        /// \param clicks The platform click count, used for double-click toggling.
        /// \return Whether the inspector consumed the press.
        auto inspector_pointer_down(float x, float y, int clicks = 1) -> bool;

        /// Releases the inspector's pointer capture.
        /// \return Whether the inspector had captured the press.
        auto inspector_pointer_up(float x, float y) -> bool;

        /// Scrolls the tree when the pointer is over the panel.
        /// \return Whether the inspector consumed the wheel event.
        auto inspector_wheel(float x, float y, float delta) -> bool;

        /// Handles inspector keyboard navigation.
        /// \return Whether the inspector consumed the key.
        auto inspector_key(std::uint32_t key) -> bool;

        /// Gives keyboard navigation back to the application.
        void inspector_release_focus() noexcept;

        /// Clears the pinned tree selection.
        void inspector_clear_selection() noexcept;

        /// Sets the widget that owns keyboard focus. Focused widgets draw a
        /// focus-colored border.
        /// \param id The focused widget, or \c std::nullopt when nothing is
        /// focused.
        void set_focused(std::optional<widget::widget_id> id) noexcept;

        /// Sets the caret and selection drawn by a focused text input.
        /// \param id The text input widget.
        /// \param selection The caret and anchor byte offsets.
        /// \param scroll_y Vertical scroll of a multiline field, in points.
        void set_text_selection(std::optional<widget::widget_id> id,
                                widget::text_selection           selection,
                                float                            scroll_y = 0.F) noexcept;

        void set_viewport(math::vec2 viewport) noexcept;

        /// Sets the ratio of physical output pixels to logical layout points.
        /// Layout stays in points; fonts, shapes, and glyph positions are
        /// rasterized at \p scale so high-DPI windows stay sharp.
        void set_pixel_scale(float scale) noexcept;

        /// Sets the in-progress IME composition shown by a text input.
        /// \param id The editing text input, or \c std::nullopt to clear it.
        /// \param text The composition text.
        /// \param caret The caret byte offset inside \p text.
        void set_preedit(std::optional<widget::widget_id> id,
                         std::string                      text,
                         std::size_t                      caret) noexcept;

        /// Returns the caret rectangle of a text input in logical window
        /// coordinates. The runtime uses it to place IME candidate windows.
        /// \return The caret rectangle, or \c std::nullopt when the node is not
        /// a text input or its font cannot be measured.
        [[nodiscard]]
        auto text_input_caret_rect(const widget::node_data      &node,
                                   const math::rect             &bounds,
                                   const widget::text_selection &selection)
            -> std::optional<math::rect>;

    private:
        struct impl;
        std::unique_ptr<impl> m_impl;
    };
}
