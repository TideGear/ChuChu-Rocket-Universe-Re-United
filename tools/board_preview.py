"""Render a small board diagram from the selected level's 3D tile data."""
from math import sqrt
from PIL import Image, ImageDraw
import UnityPy


def xyz(v):
    return v["x"], v["y"], v["z"]


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def unit(a):
    length = sqrt(dot(a, a))
    return tuple(v / length for v in a) if length else (0, 1, 0)


def cross(a, b):
    x, y, z = a
    i, j, k = b
    return (y*k - z*j, z*i - x*k, x*j - y*i)


def render(field, setup):
    camera = (-0.35, 1, -0.8)
    if setup["m_cameraSnapshotIsSet"]:
        camera = xyz(setup["m_cameraSnapshotPosition"])
    elif setup["m_cameraPositionIsOverriden"]:
        camera = xyz(setup["m_cameraPosition"])
    eye = unit(camera)
    horizontal = unit(cross(eye, (0, 1, 0))) if abs(eye[1]) < .99 else (1, 0, 0)
    vertical = cross(horizontal, eye)
    tiles = []
    for node in field["GameFieldNodes"]:
        normal = xyz(node["Normal"])
        pos = xyz(node["Pos"])
        u = unit(xyz(node["Direction"]))
        v = cross(normal, u)
        corners = []
        for a, b in [(-1, -1), (1, -1), (1, 1), (-1, 1)]:
            point = tuple(p + .5 * (a*x + b*y) for p, x, y in zip(pos, u, v))
            corners.append((dot(point, horizontal), dot(point, vertical)))
        color = (255, 183, 63) if node["NodeType"] else (50, 214, 255)
        light = .45 + .55 * max(0, dot(normal, eye))
        tiles.append((dot(pos, eye), corners, tuple(round(c * light) for c in color)))
    canvas = Image.new("RGBA", (512, 512))
    draw = ImageDraw.Draw(canvas)
    if not tiles:
        draw.ellipse((150, 180, 362, 392), fill="#243D71", outline="white", width=6)
        draw.text((256, 286), "?", font_size=96, anchor="mm")
        return canvas
    xs, ys = zip(*(pt for _, corners, _ in tiles for pt in corners))
    width, height = max(xs) - min(xs), max(ys) - min(ys)
    scale = min(330 / max(.01, width), 220 / max(.01, height))
    for depth, corners, rgb in sorted(tiles):
        coords = [(256 + scale*(x-min(xs)-width/2), 292 - scale*(y-min(ys)-height/2))
                  for x, y in corners]
        draw.polygon(coords, fill=rgb, outline="#122552", width=2)
    return canvas


def write_preview(source, dest, sprite_id, field, setup):
    # The planet sprite uses a tight mesh. The generated board occupies its
    # central rectangle. The original screenshot bundle stays untouched.
    env = UnityPy.load(source.read_bytes())
    objs = {o.path_id: o for o in env.objects}
    sprite = objs[sprite_id].read_typetree()
    texture = objs[sprite["m_RD"]["texture"]["m_PathID"]]
    raw = texture.read_typetree()
    if (raw["m_Width"], raw["m_Height"], raw["m_TextureFormat"]) != (512, 512, 4):
        raise ValueError("Unexpected preview texture format")
    raw["image data"] = render(field, setup).transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes()
    raw["m_StreamData"] = dict(offset=0, size=0, path="")
    texture.save_typetree(raw)
    dest.write_bytes(env.file.save(packer="lz4"))
