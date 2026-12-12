#version 450
// GPU port of scene.cpp's shade(): each fragment takes 4x4 samples, maps them from scene space
// back into the shape's rest space with the pose the server computed, and tests the shape.
// Where the rectangle goes: the same block in rect.vert and the shaders drawn with it.
layout(std140, binding = 1) uniform RectBlock {
    vec4 u_rect;   // x, y (from the top), width, height in layer pixels
    vec2 u_layer;  // layer size in pixels
};
layout(std140, binding = 0) uniform ShapeBlock {
    vec4 u_color;
    vec4 u_color2;
    vec4 u_geo0;   // x y x2 y2
    vec4 u_geo1;   // w h r thickness
    vec4 u_geo2;   // count spacing mark belt_offset
    vec4 u_pose0;  // dx dy cos sin
    vec4 u_pose1;  // pivot.xy sx sy
    vec4 u_pose2;  // anchor.xy alpha hue
    vec4 u_clip;
    vec3 u_map;    // scene -> layer pixels: origin x, origin y (from top), pixels per unit
    float u_scale;
    vec2 u_res;    // target pixels per layer pixel (below 1 when the slide is drawn small)
    int u_kind;
    int u_npts;
    vec2 u_pts[64];
};
layout(binding = 2) uniform sampler2D u_bitmap;
layout(location = 0) out vec4 o_color;

const float PI = 3.14159265358979;

float pmod(float a, float m) { return a - m * floor(a / m); }

float seg_dist(vec2 p, vec2 a, vec2 b) {
    vec2 v = b - a;
    float l2 = dot(v, v);
    float k = l2 > 0.0 ? clamp(dot(p - a, v) / l2, 0.0, 1.0) : 0.0;
    return length(p - (a + k * v));
}

vec3 shift_hue(vec3 c, float deg) {
    float mx = max(c.r, max(c.g, c.b));
    float mn = min(c.r, min(c.g, c.b));
    float d = mx - mn;
    if (d <= 0.0) return c;
    float h;
    if (mx == c.r) h = 60.0 * pmod((c.g - c.b) / d, 6.0);
    else if (mx == c.g) h = 60.0 * ((c.b - c.r) / d + 2.0);
    else h = 60.0 * ((c.r - c.g) / d + 4.0);
    h = pmod(h + deg, 360.0);
    float x = d * (1.0 - abs(pmod(h / 60.0, 2.0) - 1.0));
    int s = int(h / 60.0);
    vec3 o = s == 0 ? vec3(d, x, 0) : s == 1 ? vec3(x, d, 0) : s == 2 ? vec3(0, d, x)
           : s == 3 ? vec3(0, x, d) : s == 4 ? vec3(x, 0, d) : vec3(d, 0, x);
    return o + mn;
}

vec4 shade(vec2 q) {
    float ex = u_geo0.x, ey = u_geo0.y, r = u_geo1.z, th = u_geo1.w;
    vec4 col = u_color;
    vec4 none = vec4(0.0);
    if (u_kind == 0) {  // rect
        if (q.x < ex || q.y < ey || q.x >= ex + u_geo1.x || q.y >= ey + u_geo1.y) return none;
        if (th > 0.0 && q.x >= ex + th && q.y >= ey + th && q.x < ex + u_geo1.x - th && q.y < ey + u_geo1.y - th) return none;
        return col;
    }
    if (u_kind == 1) {  // circle
        float d = length(q - u_geo0.xy);
        if (d > r || (th > 0.0 && d < r - th)) return none;
        return col;
    }
    if (u_kind == 2) {  // wheel
        float d = length(q - u_geo0.xy);
        if (d > r) return none;
        float rim = th > 0.0 ? th : max(1.0, r * 0.18);
        if (d >= r - rim) return col;
        if (d <= max(1.0, r * 0.22)) return u_color2;
        float spokes = u_geo2.x > 0.0 ? u_geo2.x : 5.0;
        float a = atan(q.y - ey, q.x - ex);
        float st = 2.0 * PI / spokes;
        float rel = pmod(a + st / 2.0, st) - st / 2.0;
        float hw = max(0.6, r * 0.07);
        return (abs(d * sin(rel)) <= hw && cos(rel) > 0.0) ? col : none;
    }
    if (u_kind == 3) {  // gear
        float d = length(q - u_geo0.xy);
        float depth = max(1.5, r * 0.2);
        if (d > r) return none;
        if (d <= max(1.0, r * 0.25)) return u_color2;
        if (d <= r - depth) return col;
        float teeth = u_geo2.x > 0.0 ? u_geo2.x : 12.0;
        float f = pmod(atan(q.y - ey, q.x - ex) / (2.0 * PI) * teeth, 1.0);
        float k = (d - (r - depth)) / depth;
        return abs(f - 0.5) <= 0.30 - 0.10 * k ? col : none;
    }
    if (u_kind == 4) {  // belt
        vec2 l = u_geo0.zw - u_geo0.xy;
        float len = length(l);
        vec2 u = len > 0.0 ? l / len : vec2(1.0, 0.0);
        vec2 p = q - u_geo0.xy;
        float along = dot(p, u);
        float across = -p.x * u.y + p.y * u.x;
        float dist;
        float s;
        if (along < 0.0) {
            dist = length(vec2(along, across));
            float psi = atan(across, along);
            if (psi < 0.0) psi += 2.0 * PI;
            s = 2.0 * len + PI * r + (psi - PI / 2.0) * r;
        } else if (along > len) {
            dist = length(vec2(along - len, across));
            s = len + (atan(across, along - len) + PI / 2.0) * r;
        } else {
            dist = abs(across);
            s = across < 0.0 ? along : len + PI * r + (len - along);
        }
        float bt = th > 0.0 ? th : 2.0;
        if (abs(dist - r) > bt / 2.0) return none;
        if (u_geo2.z > 0.0 && pmod(s - u_geo2.w, u_geo2.y) < u_geo2.z) return u_color2;
        return col;
    }
    if (u_kind == 5) {  // line
        float half_w = (th > 0.0 ? th : 1.0) / 2.0;
        return seg_dist(q, u_geo0.xy, u_geo0.zw) <= half_w ? col : none;
    }
    if (u_kind == 6) {  // poly
        bool inside = false;
        for (int i = 0, j = u_npts - 1; i < u_npts; j = i++) {
            vec2 a = u_pts[i];
            vec2 b = u_pts[j];
            if ((a.y > q.y) != (b.y > q.y) && q.x < (b.x - a.x) * (q.y - a.y) / (b.y - a.y) + a.x) inside = !inside;
        }
        return inside ? col : none;
    }
    if (u_kind == 7) {  // text (block-font mask, one texel per font pixel)
        if (q.x < ex || q.y < ey) return none;
        ivec2 t = ivec2(floor((q - u_geo0.xy) / u_scale));
        ivec2 size = textureSize(u_bitmap, 0);
        if (t.x >= size.x || t.y >= size.y) return none;
        return texelFetch(u_bitmap, t, 0).a > 0.5 ? col : none;
    }
    if (u_kind == 8) {  // image
        if (q.x < ex || q.y < ey || q.x >= ex + u_geo1.x || q.y >= ey + u_geo1.y) return none;
        return texture(u_bitmap, (q - u_geo0.xy) / u_geo1.xy);
    }
    return none;
}

void main() {
    // The target pixel's corner from the top-left, samples inside it, then each into layer
    // pixels and scene units.
    vec2 pix = vec2(gl_FragCoord.x, u_layer.y * u_res.y - gl_FragCoord.y) - vec2(0.5);
    vec4 acc = vec4(0.0);  // premultiplied
    for (int j = 0; j < 4; ++j) {
        for (int i = 0; i < 4; ++i) {
            vec2 w = ((pix + (vec2(i, j) + 0.5) / 4.0) / u_res - u_map.xy) / u_map.z;
            if (w.x < u_clip.x || w.x >= u_clip.z || w.y < u_clip.y || w.y >= u_clip.w) continue;
            // Undo the translation, the rotation about the pivot, then the scaling about the anchor.
            vec2 q0 = w - u_pose0.xy - u_pose1.xy;
            vec2 ur = vec2(u_pose0.z * q0.x + u_pose0.w * q0.y, -u_pose0.w * q0.x + u_pose0.z * q0.y) + u_pose1.xy;
            vec2 q = (ur - u_pose2.xy) / u_pose1.zw + u_pose2.xy;
            vec4 c = shade(q);
            if (c.a <= 0.0) continue;
            if (u_pose2.w != 0.0) c.rgb = shift_hue(c.rgb, u_pose2.w);
            float a = c.a * u_pose2.z;
            acc += vec4(c.rgb * a, a);
        }
    }
    o_color = acc / 16.0;
}
