def mix_channel(frm, to, t, denom):
    return frm + (to - frm) * t // denom

def mix_rgb(frm, to, t, denom):
    if denom <= 0:
        return frm
    if t < 0:
        t = 0
    if t > denom:
        t = denom
    r = mix_channel((frm >> 16) & 0xFF, (to >> 16) & 0xFF, t, denom)
    g = mix_channel((frm >> 8) & 0xFF, (to >> 8) & 0xFF, t, denom)
    b = mix_channel(frm & 0xFF, to & 0xFF, t, denom)
    return (r << 16) | (g << 8) | b

def to_565(rgb):
    r = (rgb >> 19) & 0x1F
    g = (rgb >> 10) & 0x3F
    b = (rgb >> 3) & 0x1F
    color = (r << 11) | (g << 5) | b
    return ((color << 8) | (color >> 8)) & 0xFFFF

def gap(panel_a, panel_b):
    def chans(panel):
        color = ((panel << 8) | (panel >> 8)) & 0xFFFF
        return (((color >> 11) & 0x1F) * 8, ((color >> 5) & 0x3F) * 4, (color & 0x1F) * 8)
    a = chans(panel_a)
    b = chans(panel_b)
    return max(abs(a[i] - b[i]) for i in range(3)), a, b

violet = 0x7C3AED
pink = 0xF472B6
height = 240
denom = height - 1
scale = denom * 2
failed = 0
for y in (0, 90, 119, 239):
    t = y
    bg = to_565(mix_rgb(violet, pink, t, scale))
    eye = to_565(mix_rgb(violet, pink, t + denom, scale))
    dist, eye_rgb, bg_rgb = gap(eye, bg)
    print("y", y, "eye", eye_rgb, "bg", bg_rgb, "gap", dist)
    if dist < 48 or eye_rgb[0] <= bg_rgb[0]:
        failed += 1
print("failed", failed)
