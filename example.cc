#include <cstdint>
#include <cstdio>
#include <exception>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <SDL3/SDL_mouse.h>
#include <sleet/sleet.hh>


namespace
{
    using namespace sleet;
    using namespace sleet::literals;
    using namespace sleet::widget;

    struct state
    {
        int                      count = 0;
        std::string              name;
        std::string              notes;
        std::string              color         = "Blue";
        std::string              density       = "Comfortable";
        bool                     show_details  = true;
        bool                     notifications = true;
        bool                     autosave      = false;
        float                    volume        = 0.4F;
        std::vector<std::string> selected_files { "file_main.cpp" };
        std::vector<std::string> selected_tree_rows { "tree_src" };
        bool                     src_open = true;
        std::string              menu_choice;
        bool                     menu_open   = false;
        bool                     dialog_open = false;
    };


    struct message
    {
        enum class kind : std::uint8_t
        {
            none,
            increment,
            decrement,
            reset,
            clear,
            boost,
            name_changed,
            notes_changed,
            notes_submit,
            color_changed,
            density_changed,
            toggle_details,
            toggle_notifications,
            toggle_autosave,
            volume_changed,
            file_selection,
            tree_selection,
            tree_toggle,
            menu_toggle,
            menu_close,
            menu_pick,
            inspector_toggle,
            dialog_open,
            dialog_cancel,
            dialog_save,
            shortcut_demo,
            toast,
        };


        message(kind                     message_kind      = kind::none,
                std::string              message_text      = {},
                float                    message_value     = 0.F,
                std::vector<std::string> message_selection = {})
            : type { message_kind }, text { std::move(message_text) }, value { message_value },
              selection { std::move(message_selection) }
        {
        }


        kind                     type = kind::none;
        std::string              text;
        float                    value = 0.F;
        std::vector<std::string> selection;
    };


    using app = application<state, message>;


    [[nodiscard]]
    auto muted(std::string text) -> label_node
    { return label(std::move(text)) | text_role(font_role::caption) | text_color(0x98A2B0_rgb); }


    [[nodiscard]]
    auto contains(const std::vector<std::string> &values, std::string_view key) -> bool
    { return std::ranges::find(values, key) != values.end(); }


    [[nodiscard]]
    auto selection_label(const std::vector<std::string> &keys) -> std::string
    {
        if (keys.empty()) return "none";

        auto result = std::string {};

        for (const auto &key : keys)
        {
            auto label = key;
            if (const auto split = label.find('_'); split != std::string::npos)
                label.erase(0, split + 1);

            if (!result.empty()) result += ", ";
            result += label;
        }

        return result;
    }


    [[nodiscard]]
    auto section_title(std::string text) -> label_node
    {
        return label(std::move(text)) | text_role(font_role::heading) | text_size(16.F)
             | text_color(0xE6E8EB_rgb);
    }


    [[nodiscard]]
    auto card(column_node content) -> box_node
    {
        content |= width(sizing::fill());

        return box()[std::move(content)] | width(sizing::fill()) | padding(14.F)
             | background(0x1D2026_rgb) | border(0x2E333C_rgb);
    }


    [[nodiscard]]
    auto stat_line(std::string key, std::string value) -> row_node
    {
        return row()[muted(std::move(key)) | hexpand(),
                     label(std::move(value)) | text_color(0xE6E8EB_rgb)]
             | gap(12.F) | width(sizing::fill()) | valign(align::center);
    }


    [[nodiscard]]
    auto button_action(const std::string &action) -> std::optional<message>
    {
        if (action == "increment") return message { message::kind::increment };
        if (action == "decrement") return message { message::kind::decrement };
        if (action == "reset") return message { message::kind::reset };
        if (action == "clear") return message { message::kind::clear };
        if (action == "boost") return message { message::kind::boost };
        if (action == "details") return message { message::kind::toggle_details };
        if (action == "notifications") return message { message::kind::toggle_notifications };
        if (action == "autosave") return message { message::kind::toggle_autosave };
        if (action == "toggle_src") return message { message::kind::tree_toggle };
        if (action == "menu_toggle") return message { message::kind::menu_toggle };
        if (action == "menu_close") return message { message::kind::menu_close };
        if (action == "menu_duplicate" or action == "menu_archive" or action == "menu_delete")
            return message { message::kind::menu_pick, action.substr(5) };
        if (action == "inspector_toggle") return message { message::kind::inspector_toggle };
        if (action == "dialog_open") return message { message::kind::dialog_open };
        if (action == "dialog_cancel") return message { message::kind::dialog_cancel };
        if (action == "dialog_save") return message { message::kind::dialog_save };
        if (action == "toast") return message { message::kind::toast };
        return std::nullopt;
    }


    [[nodiscard]]
    auto density_action(const std::string &action) -> std::optional<message>
    {
        if (action == "density_compact")
            return message { message::kind::density_changed, "Compact" };
        if (action == "density_comfortable")
            return message { message::kind::density_changed, "Comfortable" };
        if (action == "density_spacious")
            return message { message::kind::density_changed, "Spacious" };
        return std::nullopt;
    }


    [[nodiscard]]
    auto view(const state &current) -> box_node
    {
        auto header = row()[column()[label("Sleet widget gallery") | text_size(28.F)
                                         | text_role(font_role::heading) | text_color(0xF3F5F8_rgb),
                                     muted("Every built-in widget in one interactive window. "
                                           "The inspector sidebar is open by default; F12 "
                                           "toggles it.")]
                                | gap(2.F),
                            spacer(), badge("v1.14.1")]
                    | gap(12.F) | width(sizing::fill()) | valign(align::center);


        auto input_card
            = card(column()[section_title("Text input"),
                            text_input(current.name, "name", "Type your name...") | autofocus(),
                            muted("Autofocused on launch. Enter submits. Ctrl+K works even "
                                  "while typing.")]
                   | gap(8.F));


        auto selection_card = card(
            column()[section_title("Combo box, checkbox, toggle, radio"), muted("Combo box"),
                     combo_box(current.color, { "Red", "Green", "Blue", "Purple" }, "color",
                               "Choose a color..."),
                     row()[checkbox("Show details", current.show_details, "details"),
                           checkbox("Auto-save", current.autosave, "autosave")]
                         | gap(16.F),
                     toggle("Notifications", current.notifications, "notifications"),
                     muted("Radio buttons"),
                     row()[radio_button("Compact", current.density == "Compact", "density_compact"),
                           radio_button("Comfortable", current.density == "Comfortable",
                                        "density_comfortable"),
                           radio_button("Spacious", current.density == "Spacious",
                                        "density_spacious")]
                         | gap(10.F) | focus_group(),
                     muted("The radio row is one Tab stop; arrow keys move inside it.")]
            | gap(8.F));


        auto slider_card
            = card(column()[section_title("Slider and progress bar"),
                            row()[label("Volume") | text_color(0xE6E8EB_rgb),
                                  slider(current.volume, "volume") | hexpand(),
                                  badge(std::format("{:.0f}%", current.volume * 100.F))]
                                | gap(10.F) | width(sizing::fill()) | valign(align::center),
                            progress_bar(current.volume, 10.F),
                            muted("Drag the slider or focus it and use the arrow keys.")]
                   | gap(10.F));


        auto notes_card = card(
            column()[section_title("Text area"),
                     text_area(current.notes, "notes", "Write a few lines...") | height(96.F),
                     muted("Enter adds a line. Ctrl/Cmd+Enter submits.")]
            | gap(8.F));


        auto wrapping_card = card(
            column()[section_title("Text wrapping"),
                     muted("The paragraph follows the card width. Resize the window to watch it "
                           "reflow."),
                     box()[label("Sleet wraps text at Unicode line-break opportunities, so long "
                                 "paragraphs stay readable in narrow cards, sidebars, and dialogs. "
                                 "Resize the window and the same text reflows without breaking "
                                 "words in the middle. Long identifiers, URLs, and file paths can "
                                 "opt into wrap-anywhere when they would otherwise overflow. "
                                 "Justified alignment expands spaces so every line except the "
                                 "last reaches both edges.")
                           | text_color(0xB8C0CC_rgb) | text_wrap(text_wrap_mode::wrap)
                           | text_align(text_alignment::justify)]
                         | width(sizing::fill()) | padding(10.F) | background_of(tone::field)
                         | border_of(tone::border) | radius(4.F)]
            | gap(8.F));


        auto file_table = table_view() | id("files") | multi_select() | height(150.F)
                        | width(sizing::grow()) | flex(1.F);
        file_table      = std::move(file_table)[table_header()[table_header_cell("Name", 2.F),
                                                               table_header_cell("Size", 1.F)]];

        const auto add_file = [&](std::string name, std::string size)
        {
            const auto action = std::format("file_{}", name);
            auto       row    = table_row(action, contains(current.selected_files, action));
            row               = std::move(
                row)[table_cell(std::move(name), 2.F), table_cell(std::move(size), 1.F)];
            file_table = std::move(file_table)[std::move(row)];
        };

        add_file("main.cpp", "12 KB");
        add_file("widgets.cc", "38 KB");
        add_file("application.cc", "64 KB");
        add_file("render_context.cc", "48 KB");
        add_file("theme.cc", "22 KB");
        add_file("layout.cc", "31 KB");
        add_file("node.cc", "18 KB");
        add_file("README.md", "9 KB");

        auto project_tree = tree_view() | id("project-tree") | multi_select() | height(150.F)
                          | width(sizing::grow()) | flex(1.F);
        project_tree
            = std::move(project_tree)[tree_item("src", "tree_src",
                                                { .depth         = 0,
                                                  .expanded      = current.src_open,
                                                  .has_children  = true,
                                                  .toggle_action = "toggle_src" })
                                      | selected(contains(current.selected_tree_rows, "tree_src"))];

        if (current.src_open)
            project_tree = std::move(project_tree)
                [tree_item(
                     "main.cpp", "tree_main.cpp",
                     { .depth = 1, .expanded = false, .has_children = false, .toggle_action = {} })
                     | selected(contains(current.selected_tree_rows, "tree_main.cpp")),
                 tree_item(
                     "widgets.cc", "tree_widgets.cc",
                     { .depth = 1, .expanded = false, .has_children = false, .toggle_action = {} })
                     | selected(contains(current.selected_tree_rows, "tree_widgets.cc")),
                 tree_item(
                     "application.cc", "tree_application.cc",
                     { .depth = 1, .expanded = false, .has_children = false, .toggle_action = {} })
                     | selected(contains(current.selected_tree_rows, "tree_application.cc"))];

        project_tree = std::move(project_tree)
            [tree_item(
                 "README.md", "tree_README.md",
                 { .depth = 0, .expanded = false, .has_children = false, .toggle_action = {} })
             | selected(contains(current.selected_tree_rows, "tree_README.md"))];

        auto strip = row() | gap(8.F) | height(40.F) | valign(align::center);
        for (auto index = 0; index < 12; ++index)
            strip = std::move(strip)[badge(std::format("Chip {:02}", index)) | width(90.F)
                                     | align_self(align::center)];

        auto horizontal_strip = column()[std::move(strip)] | id("horizontal-strip")
                              | width(sizing::fill()) | height(56.F) | clip() | scrollable()
                              | background_of(tone::field) | border_of(tone::border) | radius(4.F);

        auto catalog_card
            = card(column()[section_title("Lists, tables, and trees"),
                            row()[std::move(file_table), std::move(project_tree)] | gap(12.F)
                                | width(sizing::fill()),
                            muted("Shift-click selects a range, Ctrl-click toggles a row, and "
                                  "Ctrl+Space toggles the focused row."),
                            muted("Drag either scrollbar, middle-drag to pan, or use Shift+wheel "
                                  "for horizontal scrolling."),
                            horizontal_strip,
                            muted("Arrow keys navigate rows. Enter or a click selects. Left/Right "
                                  "collapse and expand tree branches.")]
                   | gap(8.F));


        auto ghost_label = current.show_details ? "Hide details" : "Show details";
        auto boost_content
            = to_data(row()[label("Boost") | text_color(0xF3F5F8_rgb), badge("+10")] | gap(6.F));
        auto buttons_card
            = card(column()[section_title("Buttons (all variants)"),
                            row()[button("Decrease", "decrement"),
                                  button("Increase", "increment", button_variant::primary),
                                  button(ghost_label, "details", button_variant::ghost)]
                                | gap(8.F),
                            row()[button("Clear name", "clear", button_variant::danger),
                                  button("Reset all", "reset"), button(boost_content, "boost")]
                                | gap(8.F)]
                   | gap(10.F));


        auto status_card = card(
            column()[row()[box() | size(10.F) | tone_of(tone::accent), section_title("State")]
                         | gap(8.F) | valign(align::center),
                     stat_line("Name", current.name.empty() ? "(empty)" : current.name),
                     stat_line("Color", current.color), stat_line("Density", current.density),
                     stat_line("Files", selection_label(current.selected_files)),
                     stat_line("Tree", selection_label(current.selected_tree_rows)),
                     stat_line("Count", std::format("{}", current.count)), separator(),
                     label(std::format("Volume {:.0f}%", current.volume * 100.F)) | text_size(20.F)
                         | text_color(0xE6E8EB_rgb)]
            | gap(6.F));


        auto styles_card = card(
            column()[section_title("Text styles"),
                     label("Heading") | text_role(font_role::heading) | text_size(20.F),
                     row()[muted("Caption"), label("Bold") | text_weight(font_weight::bold),
                           label("Underlined") | text_decoration(text_attribute::flag::underline)]
                         | gap(12.F),
                     label("Monospace") | text_role(font_role::code),
                     label("Serif family") | text_family("serif"),
                     row()[label("Left") | hexpand() | text_align(text_alignment::left),
                           label("Center") | hexpand() | text_align(text_alignment::center),
                           label("Right") | hexpand() | text_align(text_alignment::right)]
                         | gap(8.F) | width(sizing::fill()),
                     label("Justified text stretches spaces on every line except the last, so "
                           "both edges line up cleanly even as the window resizes.")
                         | text_color(0xB8C0CC_rgb) | text_align(text_alignment::justify)]
            | gap(8.F));


        auto actions = button("Actions", "menu_toggle") | id("menu-trigger")
                     | tooltip("Left click opens the menu; right click opens a context menu")
                     | context_menu(menu()[menu_item("Duplicate", "menu_duplicate"),
                                           menu_item("Archive", "menu_archive", true), separator(),
                                           menu_item("Delete", "menu_delete")]);
        auto menu_holder = column()[std::move(actions)] | width(sizing::fit());

        if (current.menu_open)
        {
            auto popup  = menu() | id("gallery-menu") | placement(0.F, 40.F) | modal("menu_close");
            popup       = std::move(popup)[menu_item("Duplicate", "menu_duplicate"),
                                           menu_item("Archive", "menu_archive", true), separator(),
                                           menu_item("Delete", "menu_delete")];
            menu_holder = std::move(menu_holder)[std::move(popup)];
        }

        auto overlay_card = card(
            column()[section_title("Tooltips, menus, and dialogs"),
                     muted("Hover for a tooltip. Right-click anywhere for the global menu. "
                           "Ctrl+Enter saves the dialog. Menus and dialogs trap focus; Escape "
                           "cancels."),
                     row()[std::move(menu_holder),
                           button("Edit profile", "dialog_open", button_variant::primary)
                               | id("dialog-trigger"),
                           button("Toast", "toast") | id("toast-trigger")]
                         | gap(8.F) | valign(align::center),
                     muted(current.menu_choice.empty() ? "Menu: none"
                                                       : "Menu: " + current.menu_choice)]
            | gap(10.F));


        auto left = column()[std::move(input_card), std::move(selection_card),
                             std::move(catalog_card), std::move(styles_card)]
                  | width(sizing::grow()) | flex(1.F) | gap(14.F);
        auto right
            = column()[std::move(buttons_card), std::move(slider_card), std::move(notes_card),
                       std::move(wrapping_card), std::move(overlay_card), std::move(status_card)]
            | width(sizing::grow()) | flex(1.F) | gap(14.F);


        auto footer = row()[muted("Tab moves focus. Shift-click ranges and Ctrl-click toggles. "
                                  "Drag scrollbars or middle-drag to pan. Ctrl+K fires a "
                                  "global shortcut; right-click for a global menu."),
                            spacer(), badge("interactive")]
                    | gap(12.F) | width(sizing::fill()) | valign(align::center);


        auto content
            = column()[std::move(header), separator(),
                       row()[std::move(left), std::move(right)] | gap(16.F) | width(sizing::fill()),
                       separator(), std::move(footer)]
            | padding(20.F) | gap(14.F) | size(sizing::fill());

        auto global_menu
            = menu()[menu_item("Reset demo", "reset"),
                     menu_item(current.show_details ? "Hide details" : "Show details", "details"),
                     menu_item("Toggle inspector", "inspector_toggle"), separator(),
                     menu_item("Show a toast", "toast")];

        auto root = box()[std::move(content)] | size(sizing::fill()) | background(0x14161A_rgb)
                  | context_menu(std::move(global_menu));

        if (current.dialog_open)
        {
            auto dialog = column()[label("Save changes?") | text_role(font_role::heading)
                                       | text_size(20.F) | text_color(0xF3F5F8_rgb),
                                   muted("This dialog traps Tab focus. Escape or a scrim click "
                                         "cancels."),
                                   row()[button("Cancel", "dialog_cancel"), spacer(),
                                         button("Save", "dialog_save", button_variant::primary)]
                                       | gap(8.F) | width(sizing::fill())]
                        | gap(12.F) | padding(18.F) | width(380.F) | background_of(tone::field)
                        | border_of(tone::border) | align_self(align::center) | id("dialog-panel")
                        | on_shortcut(SDLK_RETURN, SDL_KMOD_CTRL, "dialog_save");

            auto overlay = floating_box(anchor_point::center, 400) | id("dialog-overlay")
                         | backdrop() | modal("dialog_cancel");
            overlay      = std::move(overlay)[std::move(dialog)];
            root         = std::move(root)[std::move(overlay)];
        }

        return root;
    }
}


auto main() -> int
{
    try
    {
        auto instance = app { "Sleet widget gallery", 1040, 1000 };

        instance.set_inspector_enabled();
        instance.set_inspector_shown();

        instance.on_shortcut("Ctrl+K", "shortcut_demo")
            .on_boot([]() -> kei::result<std::pair<state, message>>
                     { return std::pair { state {}, message {} }; })
            .on_update(
                [&instance](state &current, const message &value) -> kei::result<>
                {
                    switch (value.type)
                    {
                    case message::kind::none:      break;
                    case message::kind::increment: current.count++; break;
                    case message::kind::decrement: current.count--; break;
                    case message::kind::reset:
                        current = state {};
                        instance.set_selected_rows("files", current.selected_files);
                        instance.set_selected_rows("project-tree", current.selected_tree_rows);
                        break;
                    case message::kind::clear:         current.name.clear(); break;
                    case message::kind::boost:         current.count += 10; break;
                    case message::kind::name_changed:  current.name = value.text; break;
                    case message::kind::notes_changed: current.notes = value.text; break;
                    case message::kind::notes_submit:
                        instance.notify("Notes submitted", 2.5F);
                        break;
                    case message::kind::color_changed:   current.color = value.text; break;
                    case message::kind::density_changed: current.density = value.text; break;
                    case message::kind::toggle_details:
                        current.show_details = !current.show_details;
                        break;
                    case message::kind::toggle_notifications:
                        current.notifications = !current.notifications;
                        break;
                    case message::kind::toggle_autosave:
                        current.autosave = !current.autosave;
                        break;
                    case message::kind::volume_changed: current.volume = value.value; break;
                    case message::kind::file_selection:
                        current.selected_files = value.selection;
                        break;
                    case message::kind::tree_selection:
                        current.selected_tree_rows = value.selection;
                        break;
                    case message::kind::tree_toggle: current.src_open = !current.src_open; break;
                    case message::kind::menu_toggle: current.menu_open = !current.menu_open; break;
                    case message::kind::menu_close:  current.menu_open = false; break;
                    case message::kind::menu_pick:
                        current.menu_open   = false;
                        current.menu_choice = value.text;
                        break;
                    case message::kind::inspector_toggle: instance.toggle_inspector(); break;
                    case message::kind::dialog_open:
                        current.dialog_open = true;
                        current.menu_open   = false;
                        break;
                    case message::kind::dialog_cancel: current.dialog_open = false; break;
                    case message::kind::dialog_save:
                        current.dialog_open = false;
                        instance.notify("Profile saved", 2.5F);
                        break;
                    case message::kind::shortcut_demo:
                        instance.notify("Global shortcut Ctrl+K fired", 2.5F);
                        break;
                    case message::kind::toast:
                        instance.notify("This is a toast notification", 3.F);
                        break;
                    }
                    return {};
                })
            .on_view(view)
            .on_event(
                [](const event &input) -> std::optional<message>
                {
                    switch (input.type)
                    {
                    case event::kind::mouse_up:
                        if (input.button != SDL_BUTTON_LEFT) return std::nullopt;
                        [[fallthrough]];
                    case event::kind::activate:
                        if (const auto result = button_action(input.action)) return result;
                        return density_action(input.action);

                    case event::kind::key_down:
                        if (input.action == "dialog_cancel")
                            return message { message::kind::dialog_cancel };
                        if (input.action == "dialog_save")
                            return message { message::kind::dialog_save };
                        if (input.action == "menu_close")
                            return message { message::kind::menu_close };
                        if (input.action == "shortcut_demo")
                            return message { message::kind::shortcut_demo };
                        return std::nullopt;

                    case event::kind::text_edit:
                        if (input.action == "name")
                            return message { message::kind::name_changed, input.text };
                        if (input.action == "notes")
                            return message { message::kind::notes_changed, input.text };
                        return std::nullopt;

                    case event::kind::submit:
                        if (input.action == "notes") return message { message::kind::notes_submit };
                        return std::nullopt;

                    case event::kind::selection_changed:
                        if (input.action == "color")
                            return message { message::kind::color_changed, input.text };
                        if (input.action.starts_with("file_"))
                            return message {
                                message::kind::file_selection, {}, 0.F, input.selection
                            };
                        if (input.action.starts_with("tree_"))
                            return message {
                                message::kind::tree_selection, {}, 0.F, input.selection
                            };
                        return std::nullopt;

                    case event::kind::slider_changed:
                        if (input.action == "volume")
                            return message { message::kind::volume_changed, {}, input.value };
                        return std::nullopt;

                    default: return std::nullopt;
                    }
                });

        return instance.run();
    }
    catch (const std::exception &failure)
    {
        std::fprintf(stderr, "sleet: %s\n", failure.what());
        return 1;
    }
}
