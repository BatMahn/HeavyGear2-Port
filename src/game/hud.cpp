#include "hud.h"

#include <algorithm>
#include <cmath>

#include "../render/hudfont.h"
#include "scene.h"

namespace hg2 {

void Hud::quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32_t c) {
    auto mk = [&](float x, float y, float u, float v) {
        Vertex o{};
        o.pos[0] = x, o.pos[1] = y, o.pos[2] = 0;
        o.normal[1] = 1;
        o.uv[0] = u, o.uv[1] = v;
        o.color[0] = uint8_t(c >> 24), o.color[1] = uint8_t(c >> 16), o.color[2] = uint8_t(c >> 8), o.color[3] = uint8_t(c);
        return o;
    };
    Vertex a = mk(x0, y0, u0, v0), b = mk(x1, y0, u1, v0), cc = mk(x1, y1, u1, v1), d = mk(x0, y1, u0, v1);
    v_.insert(v_.end(), {a, b, cc, a, cc, d});
}

void Hud::rect(float x, float y, float w, float h, uint32_t c) {
    // solid cell (index 95) of the font atlas
    float u = ((95 % kFontCols) * kFontCellW + kFontCellW * 0.5f) / float(kFontW);
    float v = ((95 / kFontCols) * kFontCellH + kFontCellH * 0.5f) / float(kFontH);
    quad(x, y, x + w, y + h, u, v, u, v, c);
}

void Hud::frame(float x, float y, float w, float h, uint32_t c, float t) {
    rect(x, y, w, t, c), rect(x, y + h - t, w, t, c), rect(x, y, t, h, c), rect(x + w - t, y, t, h, c);
}

float Hud::textWidth(const std::string& s, float scale) const { return float(s.size()) * kFontCellW * scale; }
float Hud::lineHeight(float scale) const { return kFontCellH * scale; }

std::vector<std::string> Hud::wrapText(const std::string& text, float width, float scale) const {
    const size_t columns = size_t(std::max(1.f, width / (kFontCellW * scale)));
    std::vector<std::string> lines;
    for (size_t start = 0; start < text.size();) {
        size_t end = std::min(text.size(), start + columns);
        const size_t newline = text.find('\n', start);
        if (newline <= end) end = newline;
        else if (end < text.size()) {
            const size_t space = text.rfind(' ', end);
            if (space != std::string::npos && space > start) end = space;
        }
        size_t trimmed = end;
        while (trimmed > start && (text[trimmed - 1] == ' ' || text[trimmed - 1] == '\r')) --trimmed;
        lines.push_back(text.substr(start, trimmed - start));
        start = end;
        if (start < text.size() && text[start] == '\n') ++start;
        else while (start < text.size() && text[start] == ' ') ++start;
    }
    return lines;
}

void Hud::text(float x, float y, const std::string& s, uint32_t c, float scale) {
    float cx = x;
    for (char ch : s) {
        int i = (unsigned char)ch;
        if (i == '\n') {
            cx = x, y += kFontCellH * scale;
            continue;
        }
        if (i < 32 || i > 126) i = '?';
        i -= 32;
        if (i) {
            float u0 = float((i % kFontCols) * kFontCellW) / kFontW, v0 = float((i / kFontCols) * kFontCellH) / kFontH;
            float u1 = u0 + float(kFontCellW) / kFontW, v1 = v0 + float(kFontCellH) / kFontH;
            // 1-pixel shadow keeps text readable over bright terrain
            quad(cx + scale, y + scale, cx + kFontCellW * scale + scale, y + kFontCellH * scale + scale, u0, v0, u1, v1,
                 0x000000c0u & (0xffffff00u | (c & 0xff)));
            quad(cx, y, cx + kFontCellW * scale, y + kFontCellH * scale, u0, v0, u1, v1, c);
        }
        cx += kFontCellW * scale;
    }
}

TacticalMap::Layout TacticalMap::layout(int width, int height) {
    const float s = std::max(1.f / 680.f, std::min(float(width) / 680.f, float(height) / 460.f));
    const float map = std::min(width - 220 * s, height - 80 * s);
    const float x = (width - map - 208 * s) * 0.5f;
    const float y = (height - map) * 0.5f;
    return {{x, y, map, map}, {x + map + 12 * s, y, 196 * s, map}, s};
}

TacticalMap::Box TacticalMap::Layout::button(int index) const {
    return {panel.x, panel.y + (24 + 29 * index) * scale, panel.w, 24 * scale};
}

void TacticalMap::pan(float x, float z) {
    // The north-up map follows the cockpit compass. Increasing world X moves west.
    center_.x -= x * span_;
    center_.z += z * span_;
}

void TacticalMap::zoom(float steps) {
    span_ = std::clamp(span_ * std::pow(0.75f, steps), 128.f, 4096.f);
}

std::optional<Vec3> TacticalMap::pointAt(float x, float y, int width, int height) const {
    const Box b = layout(width, height).chart;
    if (!b.contains(x, y)) return {};
    return center_ + Vec3((0.5f - (x - b.x) / b.w) * span_, 0, ((y - b.y) / b.h - 0.5f) * span_);
}

std::optional<TacticalMap::Button> TacticalMap::buttonAt(float x, float y, int width, int height) const {
    const Layout l = layout(width, height);
    for (int i = 0; i < ButtonCount; ++i)
        if (l.button(i).contains(x, y)) return Button(i);
    return {};
}

float TacticalMap::pickRadius(int width, int height) const {
    const Layout l = layout(width, height);
    return 11 * l.scale * span_ / l.chart.w;
}

void TacticalMap::terrainView(FrameParams& frame, int width, int height) const {
    if (width <= 0 || height <= 0) return;
    const Box b = layout(width, height).chart;
    frame.eye = center_ + Vec3(0, 1500.f, 0);
    frame.view = Mat4::lookAt(frame.eye, center_, Vec3(0, 0, -1));
    frame.proj = Mat4::identity();
    frame.proj.m[0][0] = 2 * b.w / (width * span_);
    frame.proj.m[1][1] = 2 * b.h / (height * span_);
    frame.proj.m[2][2] = 1.f / 4096.f;
    // Place the map camera's orthographic image in the same window rectangle as the map markers and input.
    frame.proj.m[3][0] = 2 * (b.x + b.w * 0.5f) / width - 1;
    frame.proj.m[3][1] = 1 - 2 * (b.y + b.h * 0.5f) / height;
    frame.fogIntensity = 0;
    frame.clearColor = Vec3(0.08f, 0.15f, 0.18f);
}

void TacticalMap::draw(Hud& hud, const Scene& scene, const std::vector<Marker>& markers, const std::string& recipient,
                       Placement placement, float mouseX, float mouseY, const std::string& status,
                       const std::vector<std::string>& settings, bool renderedTerrain) const {
    const Layout l = layout(hud.width(), hud.height());
    const Box b = l.chart;
    const float s = l.scale;
    const uint32_t text = 0xcde9f1ffu, accent = 0x87e2eeffu;
    constexpr uint32_t background = 0x09131bffu;
    if (renderedTerrain) {
        const float right = b.x + b.w, bottom = b.y + b.h;
        hud.rect(0, 0, float(hud.width()), b.y, background);
        hud.rect(0, bottom, float(hud.width()), hud.height() - bottom, background);
        hud.rect(0, b.y, b.x, b.h, background);
        hud.rect(right, b.y, hud.width() - right, b.h, background);
    } else {
        hud.rect(0, 0, float(hud.width()), float(hud.height()), background);
        hud.rect(b.x, b.y, b.w, b.h, 0x14252effu);
    }
    hud.text(b.x, b.y - 28 * s, "TACTICAL MAP", text, 1.25f * s);

    const Vec3 origin = center_ - Vec3(span_ * 0.5f, 0, span_ * 0.5f);
    const auto screenX = [&](float x) { return b.x + b.w - (x - origin.x) * b.w / span_; };
    if (!renderedTerrain && scene.hasTerrain()) {
        constexpr int cells = 32;
        const float step = span_ / cells, pixel = b.w / cells;
        for (int z = 0; z < cells; ++z)
            for (int x = 0; x < cells; ++x) {
                const float px = origin.x + (cells - x - 0.5f) * step, pz = origin.z + (z + 0.5f) * step;
                if (px < 0 || px >= 4096 || pz < 0 || pz >= 4096) continue;
                const float h = scene.groundHeight(px, pz);
                const Surface* surface = scene.surfaceAt(px, pz);
                const int shade = std::clamp(int(73 + h * 0.29f + 3 * (h - scene.groundHeight(px - step * 0.5f, pz))), 35, 155);
                const uint32_t land = (uint32_t(shade * 4 / 5) << 24) | (uint32_t(shade) << 16) | (uint32_t(shade * 3 / 4) << 8) | 0xffu;
                const uint32_t color = surface && surface->damage > 0 ? 0x954b31ffu
                    : scene.mission().hasWater && h < scene.waterLevel() ? 0x204866ffu : land;
                hud.rect(b.x + x * pixel, b.y + z * pixel, pixel, pixel, color);
            }
    } else if (!renderedTerrain) {
        // Ship decks and station hulls expose their walkable surfaces through the scene's hull graphs.
        const float nodeSize = std::clamp(7.f * b.w / span_, 1.5f * s, 7.f * s);
        for (const auto& graph : scene.walkGraphs())
            for (const Vec3& node : graph.nodes) {
                const float x = screenX(node.x);
                const float y = b.y + (node.z - origin.z) * b.h / span_;
                if (b.contains(x - nodeSize, y - nodeSize) && b.contains(x + nodeSize, y + nodeSize))
                    hud.rect(x - nodeSize * 0.5f, y - nodeSize * 0.5f, nodeSize, nodeSize, 0x658391ffu);
            }
    }
    for (int i = 1; i < 8; ++i) {
        float d = b.w * float(i) / 8;
        hud.rect(b.x + d, b.y, s, b.h, 0x8bd0dc22u);
        hud.rect(b.x, b.y + d, b.w, s, 0x8bd0dc22u);
    }
    hud.frame(b.x, b.y, b.w, b.h, 0x52828dffu, s);
    hud.text(b.x + 6 * s, b.y + 5 * s, "N", accent, s);
    for (const Marker& marker : markers) {
        const float x = screenX(marker.position.x);
        const float y = b.y + (marker.position.z - origin.z) * b.h / span_;
        if (x < b.x + 8 * s || x > b.x + b.w - 8 * s || y < b.y + 8 * s || y > b.y + b.h - 8 * s) continue;
        hud.rect(x - 3 * s, y - 3 * s, 6 * s, 6 * s, marker.color);
        if (marker.selected) hud.frame(x - 7 * s, y - 7 * s, 14 * s, 14 * s, text, s);
        if (!marker.label.empty()) {
            const auto lines = hud.wrapText(marker.label, b.w - 4 * s, 0.72f * s);
            const std::string& label = lines.front();
            const float labelX = std::clamp(x + 8 * s, b.x + s, b.x + b.w - hud.textWidth(label, 0.72f * s) - s);
            hud.text(labelX, y - 8 * s, label, marker.color, 0.72f * s);
        }
    }
    const int lastButton = settings.empty() ? Close : int(settings.size()) - 1;
    float statusY = l.button(lastButton).y + 29 * s;
    for (const auto& line : hud.wrapText(status, l.panel.w, 0.72f * s)) {
        hud.text(l.panel.x, statusY, line, accent, 0.72f * s);
        statusY += 13 * s;
    }

    hud.text(l.panel.x, l.panel.y + 3 * s, settings.empty() ? "SQUAD ORDERS" : "COMBAT SETTINGS", accent, 0.9f * s);
    const std::string labels[] = {recipient, placement == Placement::Move ? "SELECT DESTINATION" : "MOVE", "ATTACK TARGET",
                                  placement == Placement::Defend ? "SELECT DEFENCE POINT" : "DEFEND",
                                  "HOLD GROUND", "REGROUP", "FIRE AT WILL", "GO TO NAV POINT",
                                  placement == Placement::Nav ? "SELECT NAV LOCATION" : "SET NAV POINT", "CENTER MAP",
                                  "COMBAT SETTINGS", placement == Placement::Scout ? "SELECT SCOUT POINT" : "SCOUT", "RETURN TO GEAR"};
    for (int i = 0; i <= lastButton; ++i) {
        const Box q = l.button(i);
        const std::string& label = settings.empty() ? labels[i] : settings[size_t(i)];
        const bool hot = q.contains(mouseX, mouseY) || (placement == Placement::Move && i == Move) ||
                         (placement == Placement::Nav && i == SetNav) || (placement == Placement::Defend && i == Defend) ||
                         (placement == Placement::Scout && i == Scout);
        hud.rect(q.x, q.y, q.w, q.h, hot ? 0x2c5465ffu : 0x152a37ffu);
        hud.frame(q.x, q.y, q.w, q.h, hot ? accent : 0x416573ffu, s);
        const float font = std::min(0.8f * s, 0.8f * s * (q.w - 12 * s) / hud.textWidth(label, 0.8f * s));
        hud.text(q.x + 6 * s, q.y + (q.h - hud.lineHeight(font)) * 0.5f, label, text, font);
    }
    hud.text(b.x, b.y + b.h + 10 * s, "WHEEL  ZOOM    ARROWS  PAN    RIGHT CLICK  REMOVE YOUR NAV", text, 0.62f * s);
    if (mouseX >= 0 && mouseY >= 0) {
        hud.rect(mouseX - 5 * s, mouseY - s, 11 * s, 2 * s, text);
        hud.rect(mouseX - s, mouseY - 5 * s, 2 * s, 11 * s, text);
    }
}

}  // namespace hg2
