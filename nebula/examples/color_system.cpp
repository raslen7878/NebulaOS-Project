#include <nebula/color.h>

class ColorSystem {
public:
    Color background;
    Color panel;
    Color text;
    Color accent;
    Color overlay;

    void initialize()
    {
        background = color_rgb(8, 12, 28);
        panel = color_rgb(20, 25, 45);
        text = color_rgb(240, 245, 255);
        accent = color_rgb(0, 180, 255);
        overlay = color_rgba(0, 180, 255, 100);
    }

    Color get_panel_color() { return color_blend(panel, overlay); }

    Color get_hover_color()
    {
        Color hover = color_rgba(0, 220, 255, 120);
        return color_blend(panel, hover);
    }

    Color get_selection_color()
    {
        Color selection = color_rgba(0, 100, 255, 150);
        return color_blend(background, selection);
    }
};
