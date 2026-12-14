"""Blender background script for the Operation Green Veil compound.
Coordinates below are game metres (x, height, z). Each module is editable
in Blender. COL_ empties describe world-axis collision boxes at full size.
"""
from pathlib import Path
from math import sin, cos, pi, ceil
from collections import defaultdict
import tempfile
import struct
import zlib
import bpy
import numpy as np
from mathutils import Vector

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'models'
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.context.preferences.filepaths.save_version = 0
rng = np.random.default_rng(763)
N = 256
v, u = np.mgrid[:N,:N] / N


def noise(nx, ny=None):
    """Tileable, smooth value noise."""
    ny = ny or nx
    grid = rng.random((ny,nx))
    x, y = u*nx, v*ny
    i,j = x.astype(int),y.astype(int)
    a,b = x-i,y-j
    a,b = a*a*(3-2*a),b*b*(3-2*b)
    return ((1-a)*grid[j,i]+a*grid[j,(i+1)%nx])*(1-b) + (
            (1-a)*grid[(j+1)%ny,i]+a*grid[(j+1)%ny,(i+1)%nx])*b


def image(name, pixels):
    # Write lossless RGBA bytes without applying a display transform to data maps.
    def chunk(tag, data):
        return struct.pack('>I',len(data))+tag+data+struct.pack('>I',zlib.crc32(tag+data))
    pixels = np.clip(pixels,0,255).astype('uint8')
    data = b''.join(b'\0'+row.tobytes() for row in pixels)
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)/(name+'.png')
        path.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',N,N,8,6,0,0,0))+
                         chunk(b'IDAT',zlib.compress(data))+chunk(b'IEND',b''))
        im = bpy.data.images.load(str(path))
        im.pack()
        return im


def finish(name, rgb, kind='paint', rough=.68, metal=.05):
    mat = bpy.data.materials.new(name)
    if not mat.use_nodes: mat.use_nodes = True
    tree = mat.node_tree
    def node(t,x,y):
        n = tree.nodes.new('ShaderNode'+t)
        n.location = (x,y)
        return n
    link = tree.links.new
    shader = tree.nodes.get('Principled BSDF')
    shader.inputs['Roughness'].default_value = rough
    shader.inputs['Metallic'].default_value = metal
    if kind == 'solid':
        shader.inputs['Base Color'].default_value = [*(np.array(rgb)/255)**2.2,1]
        return mat
    grain = noise(N)
    coarse = noise(6)*.55+noise(24)*.3+grain*.15
    streak = noise(58,5)
    relief = .48*noise(48)+.22*grain+.3*coarse
    tone = .65+coarse*.52+grain*.18
    color = np.array(rgb)*tone[:,:,None]
    alpha = np.ones_like(u)
    if kind == 'stone':
        grime = np.clip((coarse*.75+streak*.25-.58)*3,0,.8)[:,:,None]
        color = color*(1-grime)+np.array([57,65,41])*grime
        color *= np.where(grain>.977,.56,1)[:,:,None]
    elif kind == 'wood':
        grain = noise(5,100)*.7+noise(5,37)*.3
        color *= (.55+grain*.82)[:,:,None]
        relief = .72*grain+.28*relief
    elif kind == 'paint':
        wear = np.clip((.55*coarse+.25*streak+.2*grain-.647)*15,0,1)
        color = color*(1-wear[:,:,None]) + np.array([139,69,34])*(.55+grain[:,:,None])*wear[:,:,None]
        relief = relief*.53 + .22*(1-wear)
    elif kind == 'cloth':
        color *= (.9+.1*np.sin(65*u+coarse*4))[:,:,None]
    elif kind == 'marking':
        alpha = (grain*.4+coarse*.6>.39).astype(float)
    elif kind == 'wire':
        alpha = (np.minimum(abs((8*(u+v))%1-.5),abs((8*(u-v))%1-.5))<.064).astype(float)
        mat.surface_render_method = 'DITHERED'
    elif kind == 'hazard':
        color *= np.where((4*u-2*v)%1>.5,.14,1)[:,:,None]
    elif kind == 'roof':
        relief = .43*np.cos(2*pi*12*u)+.25*relief
        color *= (.8+.22*streak+.17*relief)[:,:,None]
    def tex(suffix, data, y):
        t = node('TexImage',-1050,y)
        t.image = image(name+suffix,data)
        if suffix: t.image.colorspace_settings.name = 'Non-Color'
        return t
    base = tex('', np.dstack((color,255*alpha)),450)
    link(base.outputs['Color'],shader.inputs['Base Color'])
    if kind in ('wire','marking'):
        link(base.outputs['Alpha'], shader.inputs['Alpha'])
        return mat
    dx = np.roll(relief,1,1)-np.roll(relief,-1,1)
    dy = np.roll(relief,-1,0)-np.roll(relief,1,0)
    normal = np.dstack((dx,dy,np.ones_like(u)*(.58 if kind=='roof' else .96)))
    normal /= np.linalg.norm(normal,axis=2,keepdims=True)
    t = tex('_N', np.dstack((128+127*normal,255*alpha)),100)
    n = node('NormalMap',-520,80)
    link(t.outputs[0],n.inputs['Color'])
    link(n.outputs[0],shader.inputs['Normal'])
    t = tex('_MR',np.dstack((255*alpha,255*(rough+.23*(.5-coarse)),255*metal*tone,255*alpha)),-270)
    split = node('SeparateColor',-520,-270)
    link(t.outputs[0],split.inputs[0])
    link(split.outputs[1],shader.inputs['Roughness'])
    link(split.outputs[2],shader.inputs['Metallic'])
    return mat


concrete = finish('Water stained concrete',[187,174,143],'stone',.87)
moss = finish('Mossy footings',[96,99,69],'stone',.96)
wood = finish('Cedar',[165,112,68],'wood')
steel = finish('Galvanized steel',[165,174,173],'paint',.39,.75)
iron = finish('Oxidized steel',[63,69,65],'paint',.55,.65)
teal = finish('Lagoon enamel',[42,123,118])
red = finish('Oxide red',[172,66,34])
gold = finish('Signal yellow',[248,169,38])
hazard = finish('Stripes',[246,172,40],'hazard')
roof = finish('Galvanized ribs',[121,137,139],'roof',.50,.77)
canvas = finish('Faded tarpaulin',[62,105,81],'cloth')
wire = finish('Diamond mesh',[124,136,127],'wire')
black = finish('Rubber',[26,30,31],'solid')
glass = finish('Smoked glass',[47,77,87],'solid',.21,.35)
lamp = finish('Luminous ivory',[255,244,197],'solid')
led = finish('Indicator',[86,253,195],'solid')
floor = finish('Worn screed',[138,143,130],'stone',.72)
mark = finish('Worn lane paint',[233,178,84],'marking')
white = finish('Porcelain',[214,210,187],'solid')

# Explicit faces keep sharp edges, stable UV density and consistent normals.
modules = defaultdict(list)
def face(m, points, uv=None):
    points = [Vector(p) for p in points]
    if uv is None:
        w = (points[1]-points[0]).length*.5
        h = (points[-1]-points[0]).length*.5
        uv = [(0,0),(w,0),(w,h),(0,h)]
    modules[group].append((m,points,uv))


def box(m,x,y,z,w,h,d):
    a,b = x-w/2,x+w/2
    c,e = y-h/2,y+h/2
    f,g = z-d/2,z+d/2
    p = [(a,c,f),(b,c,f),(b,e,f),(a,e,f),(a,c,g),(b,c,g),(b,e,g),(a,e,g)]
    for ids in [(0,1,2,3),(5,4,7,6),(4,0,3,7),(1,5,6,2),(3,2,6,7),(4,5,1,0)]:
        face(m,[p[i] for i in ids])


def solid(m,x,y,z,w,h,d):
    box(m,x,y,z,w,h,d)
    bounds(x,y,z,w,h,d)


def bounds(x,y,z,w,h,d):
    ob = bpy.data.objects.new('COL_'+group,None)
    ob.location = (x,z,y)
    ob.scale = (w,d,h)
    ob.empty_display_type = 'CUBE'
    ob.empty_display_size = .5
    ob.hide_render = True
    bpy.context.collection.objects.link(ob)


def rod(m,a,b,r,sides=8):
    a,b = Vector(a),Vector(b)
    axis = (b-a).normalized()
    e = axis.cross(Vector((0,1,0)) if abs(axis.y)<.98 else Vector((1,0,0))).normalized()*r
    f = axis.cross(e)
    ring = [e*cos(i*2*pi/sides)+f*sin(i*2*pi/sides) for i in range(sides)]
    for i,p in enumerate(ring):
        q = ring[(i+1)%sides]
        face(m,[a+p,b+p,b+q,a+q])
        face(m,[a,a+p,a+q])
        face(m,[b,b+q,b+p])


def pipe(m,pts,r):
    for a,b in zip(pts,pts[1:]): rod(m,a,b,r)


def cable(a,b,sag,r=.024):
    a,b=Vector(a),Vector(b)
    pipe(black,[a.lerp(b,t)+Vector((0,-4*sag*t*(1-t),0)) for t in np.linspace(0,1,13)],r)


def light(x,y,z,w):
    box(iron,x,y,z,w,.24,.17)
    box(lamp,x,y,z-.09,w-.07,.165,.025)
    for s in (-1,1): box(iron,x+s*w*.27,y,z-.115,.018,.20,.02)


def drum(x,z,r,h,m,base=0):
    rod(m,(x,base,z),(x,base+h,z),r,20)
    for y in (.03,.30,.71,.97):
        rod(iron,(x,base+y*h-.022,z),(x,base+y*h+.022,z),r+.017,20)
    rod(steel,(x+r*.54,base+h,z),(x+r*.54,base+h+.05,z),r*.13)
    bounds(x,base+h/2,z,2*r,h,2*r)


def wall(a,b):
    # Low masonry remains solid. The mesh extension above it is see-through.
    x,z = (a[0]+b[0])/2,(a[1]+b[1])/2
    w,d = abs(b[0]-a[0]),abs(b[1]-a[1])
    solid(concrete,x,.825,z,w or .6,1.65,d or .6)
    box(moss,x,.16,z,w+.02 if w else .63,.32,d+.02 if d else .63)
    box(iron,x,1.655,z,w or .65,.06,d or .65)
    count = ceil((w+d)/3.6)
    for i in range(count+1):
        px,pz = a[0]+w*i/count,a[1]+d*i/count
        box(concrete,px,.85,pz,.28 if w else .68,1.7,.28 if d else .68)
        rod(iron,(px,1.67,pz),(px,2.8,pz),.048)
    rod(iron,(a[0],2.75,a[1]),(b[0],2.75,b[1]),.035)
    face(wire,[(a[0],1.68,a[1]),(b[0],1.68,b[1]),(b[0],2.75,b[1]),(a[0],2.75,a[1])])


group='Perimeter'
for a,b in [((-20,26),(-3,26)),((3,26),(20,26)),((-20,66),(20,66)),
            ((20,26),(20,66)),((-20,26),(-20,43)),((-20,49),(-20,66))]:
    wall(a,b)

group='Gate'
for s in (-1,1):
    x=3.4*s
    solid(concrete,x,1.2,26,.6,2.4,.8)
    box(hazard,x,.95,25.58,.58,1.6,.06)
    box(teal,x,2.84,26,.34,2.35,.35)
    light(x,3.54,25.75,.65)
    # Sliding gate halves are parked alongside the flanking walls.
    mid=4.97*s
    for px in (mid-1.42,mid+1.42):
        box(iron,px,1.37,25.45,.09,2.59,.1)
    for y in (.12,1.44,2.62):
        box(iron,mid,y,25.45,2.9,.09,.11)
    face(wire,[(mid-1.4,.12,25.45),(mid+1.4,.12,25.45),(mid+1.4,2.6,25.45),(mid-1.4,2.6,25.45)])
    rod(iron,(mid-1.4,.12,25.41),(mid+1.4,2.6,25.41),.043)
    box(red,mid,1.34,25.34,1.5,.57,.055)
    z=46+3.3*s
    solid(concrete,-20,1.1,z,.8,2.2,.6)
    box(hazard,-20.43,1.15,z,.065,1.75,.56)
    box(iron,-20,2.29,z,.85,.18,.72)
    box(lamp,-20,2.49,z,.26,.26,.26)
box(iron,0,4.0,26,7.3,.24,.46)
box(teal,0,4.13,25.73,5.75,.87,.13)
box(gold,0,3.72,25.65,5.76,.065,.05)
for s in (-1,1):
    rod(iron,(3.4*s,3.0,26),(2.32*s,4,26),.072)


def tower(x,z):
    for sx in (-1,1):
        for sz in (-1,1):
            px,pz=x+sx*1.38,z+sz*1.38
            solid(wood,px,3.18,pz,.19,6.36,.19)
            box(concrete,px,.28,pz,.39,.56,.39)
            for y in (1,3.38,4.36,5.92): box(iron,px,y,pz,.22,.115,.22)
        box(wood,x,3.44,z+sx*1.38,3.3,.22,.18)
        box(wood,x+sx*1.38,3.44,z,.18,.22,3.3)
        for y in (4.02,4.55):
            box(gold,x,y,z+sx*1.56,3.22,.065,.065)
            box(gold,x+sx*1.56,y,z,.065,.065,3.22)
        for i in range(-2,3):
            box(iron,x+i*.72,4.06,z+sx*1.56,.055,.99,.055)
            box(iron,x+sx*1.56,4.06,z+i*.72,.055,.99,.055)
        box(teal,x,4.03,z+sx*1.38,2.7,.87,.09)
        box(teal,x+sx*1.38,4.03,z,.09,.87,2.7)
        for sign in (-1,1):
            rod(wood,(x+sign*1.38,2.24,z+sx*1.38),(x,3.46,z+sx*1.38),.078)
            rod(wood,(x+sx*1.38,2.24,z+sign*1.38),(x+sx*1.38,3.46,z),.078)
    solid(wood,x,3.58,z,3.42,.16,3.42)
    box(roof,x,6.3,z,3.98,.14,3.98)
    for i in range(-6,7): box(iron,x+.31*i,6.39,z,.025,.048,3.95)
    light(x,5.96,z-1.54,1.18)
    for i in range(11): rod(iron,(x-.33,.26+i*.31,z+1.58),(x+.33,.26+i*.31,z+1.58),.032)
    for s in (-1,1): rod(iron,(x+.33*s,0,z+1.58),(x+.33*s,4.44,z+1.58),.046)


for i,(x,z) in enumerate([(-17.5,30.3),(17.65,62.8)]):
    group='Lookout_%d'%i
    tower(x,z)

group='Grid'
poles=[(-9,26),(-20,41),(-20,57),(-6,66),(9,66),(20,52),(20,32),(10,26)]
for x,z in poles:
    rod(wood,(x,0,z),(x,6.22,z),.115)
    box(iron,x,5.9,z,1.64,.11,.14)
    for dx in (-.65,0,.65):
        rod(white,(x+dx,5.93,z),(x+dx,6.18,z),.061)
    light(x,4.86,z-.19,.76)
for (x,z),(xx,zz) in zip(poles,poles[1:]+poles[:1]):
    for dx in (-.65,0,.65):
        cable((x+dx,6.15,z),(xx+dx,6.15,zz),1.03+dx*.22)
cable((20,5.6,52),(15.6,4.5,52),.65,.045)

group='Lab_shell'
for x in (2.5,13.5):
    solid(concrete,x,1.75,45,5,3.5,.5)
    box(teal,x,.52,45,5.02,1.04,.54)
    box(moss,x,.115,45,5.04,.23,.58)
    for px in (x-2.36,x+2.36):
        box(wood,px,1.75,44.68,.22,3.5,.19)
        box(iron,px,.3,44.68,.25,.6,.22)
    # Opaque louvered windows keep the original closed wall sight lines.
    for side in (-1,1):
        z=45+side*.29
        box(glass,x,1.73,z,3.64,1.14,.055)
        for dx in (-1.84,-.61,.61,1.84):
            box(iron,x+dx,1.73,z+side*.05,.065,1.2,.09)
        for y in (1.14,2.32): box(wood,x,y,z,3.88,.085,.23)
        for i in range(5): box(teal,x,1.27+.21*i,z+side*.09,3.68,.055,.1)
solid(concrete,8,3.15,45,6,.7,.5)
for x in (0,16):
    solid(concrete,x,1.75,52,.5,3.5,14)
    box(teal,x,.51,52,.55,1.02,14)
    for z in range(46,60,3):
        box(wood,x,1.75,z,.61,3.5,.16)
solid(concrete,8,1.75,59,16,3.5,.5)
box(teal,8,.51,59,16,1.02,.54)
solid(roof,8,3.6,52,17.6,.2,16)
for i in range(37): box(iron,-.65+.48*i,3.72,52,.034,.05,16.04)
for z in (44,60):
    box(iron,8,3.57,z,17.82,.29,.12)
    box(red,8,3.51,z,17.83,.07,.155)
for x in (0,16):
    pipe(iron,[(x,3.56,44),(x,3.26,44.4),(x,.23,44.4),(x,.18,44.12)],.093)
    for y in (.55,2.96): box(steel,x,y,44.46,.22,.085,.24)
for x in (5,11):
    box(iron,x,1.41,44.66,.15,2.82,.18)
    box(hazard,x,1.45,44.55,.14,2.53,.036)
box(iron,8,3.11,44.64,5.85,.56,.17)
for x in (2.55,13.5): light(x,2.91,44.59,1.08)
box(teal,8,2.82,44.48,6.3,.082,.64)
for z in (46,50,54,58):
    box(iron,8,3.34,z,15.5,.22,.16)
    for x in (3,8,13):
        box(black,x,3.19,z,2.6,.12,.34)
        for dz in (-.087,.087): box(lamp,x,3.118,z+dz,2.43,.04,.108)
for x in (2,14):
    box(iron,x,3.8,53,1.7,.22,1.6)
    for i in range(5): box(steel,x,3.96+i*.118,53,1.4,.05,1.4)
    box(iron,x,4.58,53,1.65,.11,1.65)
for x in (15.22,15.67):
    rod(steel,(x,3.7,51),(x,5.49,51),.16)
    rod(iron,(x,5.4,51),(x,5.56,51),.22)


def crate(x,z,w,d,h):
    bounds(x,h/2,z,w,h,d)
    box(wood,x,h/2,z,w-.08,h-.09,d-.08)
    for s in (-1,1):
        for y in (.075,h-.075):
            box(wood,x,y,z+s*(d/2-.025),w,.145,.05)
            box(wood,x+s*(w/2-.025),y,z,.05,.145,d)
        for t in (-1,1):
            box(wood,x+t*(w/2-.08),h/2,z+s*(d/2-.025),.15,h,.058)
        for i in range(1,6): box(iron,x+w*(i/6-.5),h/2,z+s*(d/2-.04),.009,h-.3,.009)
        for y in (.14,h-.14):
            box(iron,x+s*w*.31,y,z,.082,.026,d+.034)
        box(iron,x+s*w*.31,h/2,z,.075,h+.016,d+.014)
        box(white,x+.16,h*.59,z+s*(d/2-.031),.41,.24,.029)
        for j in range(7):
            box(black,x+.026+j*.039,h*.59,z+s*(d/2-.014),.018,.14,.012)
    for i in range(7):
        box(wood,x+(i-3)*w/7,h-.022,z,w/7-.009,.04,d-.05)


def pallet(x,z,y):
    for i in range(3): box(wood,x+(i-1)*.52,y+.064,z,.113,.128,1)
    for i in range(6): box(wood,x,y+.16,z+(i-2.5)*.167,1.22,.066,.132)


for i,args in enumerate([(-8,17,2.8,1.7,1.35),(6,21,2.4,1.6,1.25),(-5,34,3,2,1.45),
                         (4,38,2.6,1.8,1.35),(-16.8,47,2.1,2,1.4),(-4,56,2.4,2.2,1.3),
                         (14,29,2.4,1.8,1.45),(3,56.5,2.4,1.8,1)]):
    group='Freight_%d'%i
    crate(*args)

group='Stores'
for i in range(4): pallet(-8,44,.196*i)
bounds(-8,.39,44,1.23,.78,1.02)
for x,z in [(-16.8,57),(-16.8,59)]: drum(x,z,.7,1.3,teal)
for x,z,m in [(-7,45,red),(-7.82,45,iron),(-6.19,45,teal),(16.6,38,red),(17.43,38,teal)]:
    drum(x,z,.36,.99,m)
# Folded waterproof cover on the western supplies.
for i in range(20):
    def fold(j):
        return (-8.71+j*.071,.83+.024*cos(j*1.9))
    a,y=fold(i)
    b,h=fold(i+1)
    face(canvas,[(a,y,43.46),(b,h,43.46),(b,h,44.54),(a,y,44.54)])
    face(canvas,[(a,.3+.11*cos(i*.6),43.41),(b,.3+.11*cos((i+1)*.6),43.41),(b,h,43.46),(a,y,43.46)])
for x in (-8.72,-7.28): box(canvas,x,.62,44,.046,.42,1.07)


def container(x,z,m):
    solid(m,x,1.29,z,6,2.58,2.36)
    for s in (-1,1):
        for i in range(26):
            box(m,x-2.78+i*.222,1.29,z+1.21*s,.103,2.31,.085)
        for y in (.1,2.47):
            box(iron,x,y,z+1.21*s,6.12,.145,.115)
            box(iron,x+3.03*s,y,z,.14,.145,2.54)
        for t in (-1,1):
            box(iron,x+3.015*s,1.29,z+1.21*t,.15,2.55,.14)
            box(m,x+3.025*s,1.29,z+.59*t,.065,2.26,1.13)
            for dz in (.28,.91):
                rod(steel,(x+3.094*s,.23,z+dz*t),(x+3.094*s,2.38,z+dz*t),.032)
                box(iron,x+3.106*s,.9,z+dz*t,.098,.082,.31)
    box(white,x-1.6,1.64,z-1.27,1.27,.68,.054)
    for j in range(3): box(iron,x-1.6,1.49+.15*j,z-1.31,1-.16*j,.05,.026)


group='Container'
container(-6,64.4,red)
group='Generator'
solid(iron,17.4,.15,35,3.54,.3,1.88)
solid(gold,17.4,.89,35,3.3,1.18,1.7)
for z in (34.13,35.87):
    box(black,16.76,.9,z,1.61,.91,.06)
    for i in range(9): box(iron,16.76,.53+i*.093,z,1.54,.035,.11)
    box(iron,18.3,.96,z,.78,.62,.074)
    box(led,18.3,1.07,z,.49,.15,.092)
box(iron,17.4,1.52,35,3.51,.1,1.86)
pipe(steel,[(16.71,1.53,35),(16.71,2.12,35),(16.26,2.12,35)],.12)
cable((18.65,1.43,35.68),(20,4.87,32),.58,.04)

# Vents, handles and service plate on the end facing the courtyard.
box(iron,15.731,.91,35,.055,.94,1.31)
for i in range(10): box(gold,15.68,.54+i*.08,35,.073,.042,1.17)
box(hazard,15.65,1.41,35,.034,.105,1.68)

group='Apron'
def line(x,z,w,d,y=.016):
    face(mark,[(x-w/2,y,z-d/2),(x+w/2,y,z-d/2),(x+w/2,y,z+d/2),(x-w/2,y,z+d/2)])

for side in (-1,1):
    for i in range(6): line(2.19*side,27.32+2.72*i,.124,1.82)
    for i in range(4): line(8+side*2.08,46.21+i*1.35,.105,1.04,.045)
for i in range(8): line(-1.72+i*.49,27.4,.252,.88)
for x,z,w,d in [(-8,44,3.8,3.2),(17.4,35,4.7,3.12),(4,38,3.25,2.52),(-5,34,3.75,2.82)]:
    for s in (-1,1):
        for t in (-1,1):
            line(x+s*(w/2-.31),z+t*d/2,.62,.086)
            line(x+s*w/2,z+t*(d/2-.36),.086,.63)
box(floor,8,.014,52,15.83,.038,13.89)
for x in range(2,16,2): box(iron,x,.033,52,.014,.003,13.74)
for z in range(47,59,2): box(iron,8,.033,z,15.76,.003,.014)
for x in (4.91,11.09):
    box(iron,x,.035,53,.4,.014,6.6)
    for i in range(46): box(steel,x,.045,49.8+.14*i,.39,.01,.067)
for x in (5.75,10.25):
    box(gold,x,.047,54.1,.081,.009,3.05)
box(hazard,8,.046,52.53,4.57,.013,.18)

group='Machinery'
for x,z,r,h in [(13.3,54.8,1.15,2.5),(13.3,57.3,.8,2)]:
    drum(x,z,r,h,steel)
    pipe(teal,[(x,h,z),(x,2.91,z),(15.34,2.91,z)],.084)
for i,m in enumerate((teal,steel,red,iron)):
    x=15.48-i*.198
    pipe(m,[(x,.18,47),(x,2.88,47),(x,2.88,58.4),(5+i*.32,2.88,58.4),
            (5+i*.32,1,58.4)],.068)
    for z in range(48,59,2): rod(iron,(x,2.88,z),(x,2.88,z+.12),.085)
for x in (11,11.38):
    pipe(steel,[(x,0,57),(x,2.5,57),(x,2.5,58.5)],.12)
    rod(red,(x,1.83,57),(x,2.11,57),.168)

group='Console'
solid(steel,8,.55,54.1,4,1.1,2.2)
solid(teal,8,1.55,54.1,3.4,.9,1.8)
box(iron,8,1.115,54.1,4.06,.105,2.29)
for dx in (-1.47,-.5,.5,1.47):
    box(iron,8+dx,.56,52.98,.91,.95,.056)
    box(teal,8+dx,.56,52.94,.846,.88,.036)
    for i in range(5): box(black,8+dx,.31+.062*i,52.91,.54,.026,.026)
    box(steel,8+dx,.85,52.91,.23,.053,.058)
box(black,8,1.59,53.026,1.94,.95,.32)
box(hazard,8,1.25,52.849,1.92,.116,.045)
box(red,7.63,1.56,52.841,.74,.412,.052)
box(gold,7.63,1.56,52.801,.49,.27,.078)
for x in (8.28,8.52,8.76):
    for y,m in [(1.48,red),(1.68,led)]:
        rod(steel,(x,y,52.89),(x,y,52.8),.085,16)
        rod(m,(x,y,52.801),(x,y,52.768),.054,16)
for x in (6.63,9.37):
    box(iron,x,1.59,53.17,.54,.69,.085)
    rod(white,(x,1.7,53.13),(x,1.7,53.105),.193,24)
    rod(black,(x,1.7,53.09),(x+.07,1.8,53.09),.014)
    for j in range(4): box(led,x-.15+j*.1,1.38,53.12,.053,.066,.05)
for i,m in enumerate((steel,iron,gold)):
    x=8.86+i*.28
    pipe(m,[(x,2,54),(x,2.32+i*.19,54),(12.66,2.32+i*.19,54)],.072)
for x in (6.46,9.53):
    box(gold,x,1.09,53.12,.072,1.8,.12)
cable((6.65,2,54.1),(8,3.3,54),.31,.045)

group='Workbench'
bounds(2.75,.5,53.6,3.5,1,1.2)
box(wood,2.75,.92,53.6,3.5,.16,1.2)
box(wood,2.75,.18,53.6,3.46,.09,1.16)
for x in (1.13,2.75,4.37):
    for z in (53.1,54.1): box(iron,x,.46,z,.104,.92,.104)
for x in (1.43,2.04,2.65):
    box(canvas,x,.484,53.54,.57,.52,.86)
    for i in range(2):
        box(white,x,1.115+.225*i,53.71,.54,.22,.62)
        box(red,x,1.115+.225*i,53.71,.096,.222,.635)
for i in range(7):
    x,z=3.12+.295*(i%4),53.35+.46*(i//4)
    rod(white,(x,1,z),(x,1.31,z),.106,12)
    rod(teal,(x,1.31,z),(x,1.39,z),.068,12)
for i in range(4):
    box(steel,2.61,.39+i*.69,58.15,3.45,.058,.88)
    for j in range(5):
        box([teal,wood,canvas][(i+j)%3],1.3+j*.62,.66+i*.69,58.16,.52,.44,.68)
for x in (.94,4.28):
    for z in (57.76,58.55): box(iron,x,1.39,z,.073,2.78,.073)
bounds(2.61,1.39,58.15,3.45,2.78,.88)
for x in (3.68,4.49):
    rod(wood,(x,.59,52.43),(x,.692,52.43),.29,16)
    for i in range(3):
        angle=i*2*pi/3
        rod(iron,(x+.24*cos(angle),0,52.43+.24*sin(angle)),(x,.62,52.43),.036)
    bounds(x,.34,52.43,.49,.68,.49)


# Swap the vertical and depth axes for Blender. Keep separate named objects
# so artists can edit individual assemblies without unpacking a merged mesh.
for name,faces in modules.items():
    vertices, polygons, coords = [],[],[]
    mats = list(dict.fromkeys(m for m,_,_ in faces))
    for m,points,uv in faces:
        start = len(vertices)
        vertices.extend((x,z,y) for x,y,z in points)
        polygons.append(tuple(range(start,len(vertices))))
        coords.extend(uv[:len(points)])
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(vertices,[],polygons)
    for m in mats: mesh.materials.append(m)
    uv_layer = mesh.uv_layers.new()
    for poly,(m,_,_) in zip(mesh.polygons,faces):
        poly.material_index = mats.index(m)
    uv_layer.data.foreach_set('uv',np.asarray(coords,dtype='f').ravel())
    mesh.update()
    obj = bpy.data.objects.new(name,mesh)
    bpy.context.collection.objects.link(obj)
    bpy.context.view_layer.objects.active = obj
    obj.select_set(True)
    bpy.ops.object.origin_set(type='ORIGIN_GEOMETRY',center='BOUNDS')
    obj.select_set(False)

bpy.ops.wm.save_as_mainfile(filepath=str(OUT/'compound.blend'),compress=True)
bpy.ops.export_scene.gltf(filepath=str(OUT/'compound.glb'),export_format='GLB',
                          export_animations=False,export_yup=True,export_materials='EXPORT')

