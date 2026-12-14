"""Bake original in-place soldier actions. Requires NumPy and SciPy.
Run python tools/create_guard_motion.py. No mesh or texture duplication.
"""
import json
import struct
from pathlib import Path
import numpy as np
from scipy.spatial.transform import Rotation

MODELS = Path(__file__).resolve().parents[1] / 'models'
source = (MODELS / 'soldier.glb').read_bytes()
length, = struct.unpack_from('<I', source, 12)
doc = json.loads(source[20:20+length])
names = [n['name'].removeprefix('mixamorig:') for n in doc['nodes']]
bones = {names[i]: n for i, n in enumerate(doc['nodes']) if 'mesh' not in n}
parent = {names[i]: k for k, n in bones.items() for i in n.get('children', [])}


def first_pose(clip):
    # The source rig uses float TRS tracks. Read the first key of each.
    anim = next(a for a in doc['animations'] if a['name'] == clip)
    result = {}
    for channel in anim['channels']:
        target = channel['target']
        acc = doc['accessors'][anim['samplers'][channel['sampler']]['output']]
        view = doc['bufferViews'][acc['bufferView']]
        offset = 28 + length + view.get('byteOffset', 0) + acc.get('byteOffset', 0)
        assert acc['componentType'] == 5126
        count = 4 if target['path'] == 'rotation' else 3
        result[names[target['node']], target['path']] = np.frombuffer(source, '<f4', count, offset)
    return result


rest, curled = first_pose('TPose'), first_pose('Run')
local, world = {}, {}
for key, node in bones.items():
    def read(attr, default):
        return rest.get((key, attr), node.get(attr, default))
    mat = np.eye(4)
    mat[:3, :3] = Rotation.from_quat(read('rotation', [0,0,0,1])).as_matrix() @ np.diag(read('scale', [1]*3))
    mat[:3, 3] = read('translation', [0]*3)
    local[key] = mat
    world[key] = world.get(parent.get(key), np.eye(4)) @ mat


def rot(axis, degrees):
    return Rotation.from_euler(axis, degrees, degrees=True).as_matrix()


def unit(v):
    return v / np.linalg.norm(v)


def swing(a, b):
    a, b = unit(a), unit(b)
    axis = np.cross(a, b)
    angle = np.arctan2(np.linalg.norm(axis), a @ b)
    return Rotation.from_rotvec(unit(axis)*angle).as_matrix() if angle > 1e-8 else np.eye(3)


def frame(action, phase):
    # Work in model metres, Y up, forward along -Z. Solve targets in world
    # space first, then convert back into the rig's local rotations.
    posed = {}
    def place(bone, delta, at=None):
        mat = posed[parent[bone]] @ local[bone]
        mat[:3,:3] = delta @ world[bone][:3,:3]
        if at is not None:
            mat[:3,3] = at
        posed[bone] = mat

    def chain(a, b, c, target, pole):
        origin = (posed[parent[a]] @ local[a])[:3,3]
        first = world[b][:3,3] - world[a][:3,3]
        second = world[c][:3,3] - world[b][:3,3]
        upper, lower = np.linalg.norm(first), np.linalg.norm(second)
        direction = unit(target-origin)
        d = np.clip(np.linalg.norm(target-origin), abs(upper-lower)+.002, upper+lower-.002)
        along = (upper**2 + d**2 - lower**2)/(2*d)
        offset = unit(pole - direction*(direction @ pole))
        bend = direction*along + offset*np.sqrt(max(0, upper**2-along**2))
        turn = swing(first, bend)
        place(a, turn)
        place(b, swing(turn @ second, direction*d-bend) @ turn)

    t = phase * 2*np.pi
    wave, lift = np.sin(t), np.cos(t)
    brace = action == 'Brace'
    prone = action in ('Crawl', 'ProneRest')
    sneak = action == 'Sneak'
    fire = action == 'CrouchFire'
    kick = np.interp(phase, [0,.16,.42,1], [0,1,.42,0]) if fire else 0
    if fire:
        wave, lift = 0, 1
    if action == 'ProneRest':
        wave, lift = 0, 0
    posed['Character'] = world['Character']
    if prone:
        rise = -.10*phase if action == 'ProneRest' else 0
        hip = [.042*wave, .235+.018*lift, .06]
        tilt, lean, twist = -84, -72+rise*150, 8*wave
    elif brace:
        hip = [0,.435,.06]
        tilt, lean, twist = -32, -77, 0
    elif sneak:
        hip = [.036*wave, .80+.024*np.cos(2*t), .035]
        tilt, lean, twist = -8, -31, 9*wave
    else:
        hip = [.018, .60+.007*wave, .045]
        tilt, lean, twist = -6, -20+kick*4, -4
    place('Hips', rot('x', tilt), hip)
    for i, name in enumerate(['Spine','Spine1','Spine2']):
        place(name, rot('y', twist*(i+1)/3) @ rot('x', lean))
    look = -24 if prone or brace else -5
    if action == 'ProneRest':
        look -= 50*phase
    place('Neck', rot('x', (lean+look)/2))
    place('Head', rot('y', twist*.48) @ rot('x', look))

    for side, s in [('Left',-1),('Right',1)]:
        u, k, f = [side+n for n in ('UpLeg','Leg','Foot')]
        a, b, h = [side+n for n in ('Arm','ForeArm','Hand')]
        posed[parent[a]] = posed["Spine2"] @ local[parent[a]]
        stride = s*wave
        if prone:
            # Alternate a bent, outward knee and a long trailing leg.
            bend = .5-.5*stride
            thigh = unit(np.array([s*(.12+.74*bend), -.24, 1-.53*bend]))
            shin = unit(np.array([-s*.18,.12+.14*bend,1]))
            place(u, swing(world[k][:3,3]-world[u][:3,3], thigh))
            place(k, swing(world[f][:3,3]-world[k][:3,3], shin))
            place(f, rot('x',-133))
            reach = [.24*s, .115+.085*max(0,s*lift), -.74-.135*stride]
            chain(a,b,h,reach, np.array([s,-1.7,.45]))
            place(h, rot('y', s*90))
        else:
            if brace:
                foot = [.22*s, .162, .61 if s>0 else .19]
            elif sneak:
                foot = [.16*s, .133+.10*max(0,-s*lift), .04+.235*stride]
            elif s < 0:
                foot = [-.21,.133,-.34]
            else:
                foot = [.22,.17,.51]
            chain(u,k,f,foot,np.array([s*.22,0,-1.]))
            place(f, rot('x', -57 if not sneak and s > 0 else 0))
            shoulder = (posed[parent[a]] @ local[a])[:3,3]
            if brace:
                chain(a,b,h,[.265*s,.12,-.48],np.array([s*.64,.15,1]))
                place(h, rot('y', s*90))
                continue
            if sneak:
                reach = [.225*s,shoulder[1]-.31,shoulder[2]-.16-.16*stride]
            else:
                reach = [.032*s,shoulder[1]+.03+.067*kick, -.505+.045*kick+.012*s]
            chain(a,b,h,reach,np.array([s*.52,-1,.16]))
            place(h, rot('z', -s*90) @ rot('y', s*90))

    result = {}
    for name in bones:
        if name in posed:
            mat = np.linalg.inv(posed[parent[name]]) @ posed[name] if name in parent else posed[name]
        else:
            mat = local[name]
        scale = np.linalg.norm(mat[:3,:3], axis=0)
        q = Rotation.from_matrix(mat[:3,:3]/scale).as_quat()
        if 'Hand' in name and not prone and not brace and name not in posed:
            q = curled.get((name,'rotation'), q)
        result[name,'rotation'] = q
        result[name,'translation'] = mat[:3,3]
        result[name,'scale'] = scale
    return result


# A standalone animation-only GLB. Constant channels use one shared time key.
out = {'asset':{'version':'2.0'}, 'animations':[], 'accessors':[], 'bufferViews':[],
       'nodes':[{'name':n['name']} for n in bones.values()]}
blob = bytearray()
cache = {}
def accessor(values):
    data = np.asarray(values, dtype='<f4')
    raw = data.tobytes()
    key = (data.shape,raw)
    if key in cache:
        return cache[key]
    index = len(out['accessors'])
    out['bufferViews'].append(dict(buffer=0,byteOffset=len(blob),byteLength=len(raw)))
    acc = dict(bufferView=index,componentType=5126,count=len(data),
               type='SCALAR' if data.ndim == 1 else 'VEC'+str(data.shape[1]))
    if data.ndim == 1:
        acc.update(min=[float(data.min())],max=[float(data.max())])
    out['accessors'].append(acc)
    blob.extend(raw)
    cache[key] = index
    return index


for action, duration, count in [('Sneak',1.25,32),('Crawl',1.65,40),('CrouchAim',2.4,32),
                                ('CrouchFire',.32,12),('ProneRest',.6,15),('Brace',.1,1)]:
    anim = dict(name=action,channels=[],samplers=[])
    samples = [frame(action,i/count) for i in range(count+1)]
    for (name,path) in samples[0]:
        data = np.array([sample[name,path] for sample in samples])
        if path == 'rotation':
            for j in range(1,len(data)):
                if data[j] @ data[j-1] < 0:
                    data[j] *= -1
        if np.allclose(data,data[0],atol=1e-6):
            data = data[:1]
        anim['channels'].append(dict(sampler=len(anim['samplers']),target=dict(node=list(bones).index(name),path=path)))
        anim['samplers'].append(dict(input=accessor(np.linspace(0,duration,len(data))),output=accessor(data)))
    out['animations'].append(anim)
out['buffers'] = [dict(byteLength=len(blob))]
header = json.dumps(out,separators=(',',':')).encode()
header += b' '*(-len(header)%4)
(MODELS/'guard_motion.glb').write_bytes(struct.pack('<4sIII4s',b'glTF',2,28+len(header)+len(blob),len(header),b'JSON')
                                       + header + struct.pack('<I4s',len(blob),b'BIN\0') + blob)
