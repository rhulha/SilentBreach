"""Build original tropical plant GLBs. Run with Python, numpy, Pillow and trimesh."""
from math import sin, cos, pi
from pathlib import Path
import numpy as np
from PIL import Image, ImageDraw
import trimesh

OUT = Path(__file__).resolve().parents[1] / "models"
rng = np.random.default_rng(4137)
rand = rng.uniform
up = np.array([0., 1., 0.])


def radial(a):
    return np.array([cos(a), 0., sin(a)])


def unit(v):
    return v / np.linalg.norm(v)


def noise(w, h):
    a = rng.normal(size=(h, w)).astype('f')
    return np.asarray(Image.fromarray(a).resize((256, 512), Image.Resampling.BICUBIC))


def texture(color, light, mask=True):
    pixels = np.empty((512, 256, 4), dtype=np.uint8)
    pixels[:, :, :3] = np.clip(light[..., None] * color, 0, 255)
    pixels[:, :, 3] = np.where(mask, 255, 0)
    return Image.fromarray(pixels)


def bark(palm):
    grain = noise(132, 60) * .09 + noise(45, 10) * .13 + noise(256, 512) * .05
    patches = noise(9, 12)
    if palm:
        ring = (np.arange(512)[:, None] / 49 + patches * .025 + noise(3, 5) * .08) % 1
        grain += .18 * np.sin(6.28 * ring) - .32 * (ring < .09)
    else:
        grain -= .3 * (noise(75, 12) > 1.1)
    return texture([130, 113, 84] if palm else [99, 95, 73], 1 + grain + .13 * patches)


def frond(kind):
    y, x = np.mgrid[0:512, 0:256]
    t = 1 - (y + .5) / 512
    side = (x - 127.5) / 128
    d = abs(side)
    vein = t - d * (.09 + .12 * t) + .018 * d*d + .009 * side
    rib = d < (.042 - .034 * t)
    light = .65 + .45 * t + .06 * noise(64, 128) + .12 * noise(6, 12) + .12 * side
    if kind == 'heliconia':
        blade = (t > .22) & (d < .92 * np.maximum(0, np.sin((t-.22) * pi / .78)) ** .63)
        light += .085 * np.sin(vein * 350) + .06 * np.sin(vein * 112)
        for split in (.27, .39, .42, .61, .66, .72):
            blade &= abs(vein - split) > np.maximum(0, d - rand(.1, .6)) * .014
        color = [94, 171, 53]
    else:
        fern = kind == 'fern'
        n = 18 if fern else 36
        i = np.floor(vein * n).astype(int).clip(0, n)
        row = i + (side > 0) * (n + 1)
        w = np.sin(np.clip((vein - .08) / .77, 0, 1) * pi) ** .68
        w *= rand(.72, .99, 2*n+2)[row]
        stripe = (vein * n) % 1
        blade = (d < w) & (abs(stripe - .5) < (.49 - .29 * d))
        light += .21 * np.sin(stripe * pi) + rand(-.18, .16, 2*n+2)[row]
        color = [64, 156, 63] if fern else [85, 145, 57]
    return texture(color, light + .39 * rib, blade | rib)


def spray():
    # A branch with individual paired leaves, used on overlapping crown cards.
    im = Image.new("RGBA", (512, 512), (53, 105, 45, 0))
    draw = ImageDraw.Draw(im)
    for i in range(13):
        b = np.array([256., 500 - i * 32.])
        e = np.array([256 + (-1)**i * rand(121, 206) * (1-i/21), max(70, b[1]-rand(104, 225))])
        draw.line([tuple(b), tuple(e)], (78, 93, 42), 4)
        for j in range(11):
            a = b + (e-b)*j/10
            for sign in (-1, 1):
                tip = a + unit(e-b)*17 + np.array([rand(-37, 37), sign*rand(20, 58)])
                draw.line([tuple(a), tuple(tip)], (95, 132, 53), 2)
                for k in range(4):
                    theta = rand(-pi, pi)
                    v = np.array([cos(theta), sin(theta)]) * rand(21, 44)
                    w = np.array([-v[1], v[0]]) * .29
                    p = a + (tip-a) * (k+1)/4
                    shade = rand(.67, 1.25) * (1.16 - p[1]/1100)
                    for s in (-1, 1):
                        points = [p, p+.35*v+s*w, p+.72*v+s*w*.73, p+v]
                        rgb = tuple(int(c*shade*(1+.11*s)) for c in (78, 147, 63))
                        draw.polygon([tuple(pt) for pt in points], rgb)
    draw.line([(256, 511), (256, 110)], (96, 114, 55), 5)
    return im


class Part:
    def __init__(self, full=True):
        self.lod = Part(False) if full else None
        self.vertices, self.uv, self.normals, self.faces = [], [], [], []

    def grid(self, rows, cols, vertex):
        start = len(self.vertices)
        for i in range(rows+1):
            for j in range(cols+1):
                p, n, uv = vertex(i/rows, j/cols)
                self.vertices.append(p)
                self.normals.append(unit(n))
                self.uv.append(uv)
                if i < rows and j < cols:
                    a = start + i*(cols+1) + j
                    b = a + cols+1
                    self.faces.extend([(a, b, a+1), (a+1, b, b+1)])

    def stem(self, a, b, r, end, sides=7):
        axis = unit(b-a)
        u = unit(np.cross(axis, [1., 0., 0.]))
        v = np.cross(axis, u)
        def vertex(t, s):
            n = u*cos(2*pi*s) + v*sin(2*pi*s)
            return a+(b-a)*t+n*(r+(end-r)*t), n, (s, t*np.linalg.norm(b-a)/2)
        self.grid(1, sides, vertex)
        # Thin hanging vines disappear at distance. Keep all structural branches.
        if r >= .1:
            self.lod.grid(1, max(4, sides//2), vertex)

    def leaf(self, base, angle, reach, height, arch, width, segments=7):
        # Arched midrib, folded blade and drooping tips.
        out, right = radial(angle), radial(angle+pi/2)
        roll = rand(-.38, .38)
        def vertex(t, s):
            offset = s*2-1
            p = base + out*reach*t + up*(height*t + arch*4*t*(1-t))
            p += width*(right*offset + up*(roll*offset - .42*abs(offset)))
            slope = (height + 4*arch*(1-2*t)) / reach
            n = unit(up - out*slope + right*(offset*.63-roll)) + up*.36
            return p, n, (.002+s*.996, .002+t*.996)
        self.grid(segments, 2, vertex)
        self.lod.grid(max(2, segments//3), 2, vertex)

    def mesh(self, image):
        mat = trimesh.visual.material.PBRMaterial(baseColorTexture=image, doubleSided=True,
                                                  alphaMode="MASK", alphaCutoff=.4)
        visual = trimesh.visual.TextureVisuals(uv=self.uv, material=mat)
        return trimesh.Trimesh(self.vertices, self.faces, vertex_normals=self.normals,
                               visual=visual, process=False)


def save(name, *parts):
    # Both files use the same material order. Distant meshes only need UVs,
    # as the renderer reuses the full-detail material textures.
    for suffix in ("", "_lod"):
        scene = trimesh.Scene()
        for part, image in parts:
            scene.add_geometry(part.lod.mesh(None) if suffix else part.mesh(image))
        scene.export(OUT / (name + suffix + ".glb"))
        print(name + suffix, len(scene.triangles), "triangles")

def palm():
    wood, leaves = Part(), Part()
    root = -up*.6
    for i in range(5):
        top = up*(i+1)*1.78 + radial(.7)*(.055*i*i)
        wood.stem(root, top, .39 if i == 0 else .23, .23, 12)
        root = top
    for i in range(24):
        age = i/23
        leaves.leaf(top - up*(age*.51), i*2.4, (1.9+3.4*sin(age*2.5))*rand(.83, 1),
                    3.9-7.5*age, .68+age*.88, rand(.63, 1.01), 10)
    save('rainforest_palm', (wood, bark(True)), (leaves, frond('palm')))


def ceiba():
    wood, leaves = Part(), Part()
    wood.stem(-up, 3*up, .83, .53, 14)
    wood.stem(3*up, 10*up, .53, .35, 14)
    for i in range(7):
        a = i*2.4
        wood.stem(up*rand(1.7, 3.5), radial(a)*rand(1.2, 2.2)-up*.72, .29, .19)
    forks = []
    for i in range(10):
        a = i*2.4
        start = up*(7+i*.29)
        fork = start + radial(a)*rand(1.3, 3.6) + up*rand(1.8, 3.7)
        forks.append(fork)
        wood.stem(start, fork, .25, .156)
        for side in (-1, 1):
            end = fork + up*rand(1.3, 2.9) + radial(a+side*.78)*rand(1., 2.35)
            wood.stem(fork, end, .16, .055)
            for j in range(18):
                angle = j*2.4
                d = radial(angle)
                reach = rand(1.75, 3.1)
                high = rand(-.85, 2.2)
                base = end - d*.29 + up*rand(-.34, .48)
                def card(t, s):
                    p = base + d*t*reach + up*(high*t + .52*sin(pi*t))
                    p += radial(angle+pi/2)*(s-.5)*3.1
                    return p, up*(.8 + high*.28) + d*(.24 + t), (s, t)
                leaves.grid(2, 1, card)
                if j % 3 != 1:
                    leaves.lod.grid(2, 1, card)
    # Lianas drape between forks, with a handful of free-hanging strands.
    for i, a in enumerate(forks):
        b = forks[(i+3) % len(forks)]
        previous = a
        sag = 1.8 + (i % 4) * .81
        for j in range(1, 10):
            t = j/9
            point = a*(1-t) + b*t - up*sag*4*t*(1-t)
            wood.stem(previous, point, .033, .033, 4)
            previous = point
        if i % 2:
            wood.stem(a, a - up*(3.3+i*.45) + radial(i)*.27, .046, .016, 4)
    save('rainforest_ceiba', (wood, bark(False)), (leaves, spray()))


def understory(kind):
    leaves = Part()
    fern = kind == 'fern'
    for i in range(13 if fern else 10):
        age = i/(12 if fern else 9)
        leaves.leaf(-up*.08, i*2.4, (.34+age)*rand(.91, 1.28),
                    (1.07 if fern else 2.7)*(1-.96*age),
                    (.23 if fern else .53)*(.5+age), .25 if fern else .37, 5)
    save('rainforest_' + kind, (leaves, frond(kind)))


if __name__ == '__main__':
    palm()
    ceiba()
    understory('heliconia')
    understory('fern')
