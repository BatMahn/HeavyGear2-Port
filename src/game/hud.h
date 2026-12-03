// Heads-up display drawn through the renderer overlay (pixel coordinates).
#pragma once
#include <optional>
#include <string>
#include <vector>

#include "../render/renderer.h"

namespace hg2 {

class Hud {
public:
    void begin(int w, int h) { v_.clear(), w_ = w, h_ = h; }
    void rect(float x, float y, float w, float h, uint32_t rgba);
    void text(float x, float y, const std::string& s, uint32_t rgba, float scale = 1.f);
    float textWidth(const std::string& s, float scale = 1.f) const;
    float lineHeight(float scale) const;
    std::vector<std::string> wrapText(const std::string& text, float width, float scale) const;
    void frame(float x, float y, float w, float h, uint32_t rgba, float t = 1.f);
    const std::vector<Vertex>& vertices() const { return v_; }
    int width() const { return w_; }
    int height() const { return h_; }

private:
    void quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t rgba);
    std::vector<Vertex> v_;
    int w_ = 0, h_ = 0;
};

class Scene;

class TacticalMap {
public:
    enum Button { Recipient, Move, Attack, Defend, Hold, Regroup, FireAtWill, GoToNav, SetNav, Center, Settings, Scout, Close, ButtonCount };
    enum class Placement { None, Move, Nav, Scout, Defend };
    struct Marker {
        Vec3 position;
        uint32_t color;
        std::string label;
        bool selected = false;
        int checkpoint = -1;
        int target = -1;
    };

    void centerOn(const Vec3& position) { center_ = position; }
    void pan(float x, float z);
    void zoom(float steps);
    std::optional<Vec3> pointAt(float x, float y, int width, int height) const;
    std::optional<Button> buttonAt(float x, float y, int width, int height) const;
    float pickRadius(int width, int height) const;
    void terrainView(FrameParams& frame, int width, int height) const;
    void draw(Hud& hud, const Scene& scene, const std::vector<Marker>& markers, const std::string& recipient,
              Placement placement, float mouseX, float mouseY, const std::string& status,
              const std::vector<std::string>& settings, bool renderedTerrain) const;

private:
    struct Box {
        float x, y, w, h;
        bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
    };
    struct Layout {
        Box chart, panel;
        float scale;
        Box button(int index) const;
    };
    static Layout layout(int width, int height);

    Vec3 center_;
    float span_ = 1024;
};

}  // namespace hg2
