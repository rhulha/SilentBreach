"""Author a non-looping skeletal collapse on the existing soldier in Blender.

Keeps soldier.glb untouched; exports soldier_animated.glb and an editable .blend.
The source model's imported Idle/Walk/Run/TPose actions are retained.
"""
from pathlib import Path
import math
import json
import bpy
from mathutils import Matrix, Vector, Quaternion

ROOT = Path(__file__).resolve().parents[1]
MODELS = ROOT / 'models'
PREVIEW = MODELS / 'previews' / 'soldier_death'
PREVIEW.mkdir(parents=True, exist_ok=True)
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.context.preferences.filepaths.save_version = 0
bpy.ops.import_scene.gltf(filepath=str(MODELS / 'soldier.glb'))
scene = bpy.context.scene
scene.render.fps = 24
rig = next(o for o in scene.objects if o.type == 'ARMATURE')
meshes = [o for o in scene.objects if o.type == 'MESH' and o.name.startswith('vanguard')]
export_objects = [o for o in scene.objects if o.name != 'Icosphere']
for obj in export_objects:
    if obj.animation_data:
        for track in obj.animation_data.nla_tracks: track.mute = True
rig.animation_data.action = bpy.data.actions['Idle']
rig.animation_data.action_slot = next(s for s in rig.animation_data.action.slots if s.identifier == 'OBCharacter')
scene.frame_set(0)
bpy.context.view_layer.update()
initial = {p.name: p.matrix_basis.copy() for p in rig.pose.bones}
hips = rig.pose.bones['mixamorig:Hips']
hip_origin = rig.matrix_world @ hips.head
initial_hips_world = rig.matrix_world @ hips.matrix
rig.animation_data.action = None
death = bpy.data.actions.new('Death')
death.use_fake_user = True
rig.animation_data.action = death

# Artist controls: hit recoil, knees buckle, weight shifts backward, asymmetric
# landing, then a small settling motion. Values are degrees and world meters.
# frame, backward lean, side roll, yaw, rear drift, thigh bend, knee bend,
# left arm spread, right arm spread, elbow release, chest bend, head turn
keys = [
    (0,   0,  0,  0,  .00,  0,   0,  0,  0,   0,  0,   0),
    (4,   8, -2, -3, -.03,  8, -14, 10,  5,  10,  7,  -8),
    (9,  19, -6, -7, -.08, 30, -54, 20, 14,   0,  5, -12),
    (16, 49, -9,-10, -.23, 26, -57, 31, 23, -23, -4, -16),
    (25,105, -9,-11, -.46,  9, -24, 30, 38, -38, -2, -20),
    (32, 98, -6,-10, -.47, 12, -27, 27, 35, -34, -4, -18),
    (42, 94, -3,-10, -.47, 10, -24, 26, 35,   0, -3, -18),
]

def controls(frame):
    for a,b in zip(keys,keys[1:]):
        if frame <= b[0]:
            t = max(0.0,min(1.0,(frame-a[0])/(b[0]-a[0])))
            t = t*t*(3-2*t)
            return [x+(y-x)*t for x,y in zip(a[1:],b[1:])]
    return list(keys[-1][1:])

def rotate_bone(name, axis, angle, body_rotation):
    p = rig.pose.bones['mixamorig:'+name]
    world = rig.matrix_world @ p.matrix
    pivot = world.translation
    direction = body_rotation.to_3x3() @ Vector(axis)
    rotation = Matrix.Rotation(math.radians(angle),4,direction)
    p.matrix = rig.matrix_world.inverted() @ Matrix.Translation(pivot) @ rotation @ Matrix.Translation(-pivot) @ world
    bpy.context.view_layer.update()

def minimum_height():
    graph = bpy.context.evaluated_depsgraph_get()
    lowest = float('inf')
    for obj in meshes:
        evaluated = obj.evaluated_get(graph)
        mesh = evaluated.to_mesh()
        lowest = min(lowest,min((evaluated.matrix_world @ v.co).z for v in mesh.vertices))
        evaluated.to_mesh_clear()
    return lowest

def settle_limb(name, child_name, direction, yaw, weight):
    p=rig.pose.bones['mixamorig:'+name]
    child=rig.pose.bones['mixamorig:'+child_name]
    world=rig.matrix_world @ p.matrix
    pivot=world.translation
    current=(rig.matrix_world @ child.head-pivot).normalized()
    target=Matrix.Rotation(math.radians(yaw),3,'Z') @ Vector(direction).normalized()
    turn=Quaternion().slerp(current.rotation_difference(target),weight).to_matrix().to_4x4()
    p.matrix=rig.matrix_world.inverted() @ Matrix.Translation(pivot) @ turn @ Matrix.Translation(-pivot) @ world
    bpy.context.view_layer.update()

for frame in range(43):
    scene.frame_set(frame)
    for p in rig.pose.bones: p.matrix_basis = initial[p.name]
    bpy.context.view_layer.update()
    lean,roll,yaw,drift,thigh,knee,left,right,elbow,chest,head = controls(frame)
    rotation = Matrix.Rotation(math.radians(yaw),4,'Z') @ Matrix.Rotation(math.radians(roll),4,'Y') @ Matrix.Rotation(math.radians(lean),4,'X')
    destination = hip_origin + Vector((.06*frame/42,drift,0))
    hips.matrix = rig.matrix_world.inverted() @ Matrix.Translation(destination) @ rotation @ Matrix.Translation(-hip_origin) @ initial_hips_world
    bpy.context.view_layer.update()
    rotate_bone('Spine1',(1,0,0),chest,rotation)
    rotate_bone('Head',(0,0,1),head,rotation)
    # Release the staggered idle stance after impact so both legs come to rest.
    settle=max(0.0,min(1.0,(frame-25)/17));settle=settle*settle*(3-2*settle)
    rotate_bone('LeftUpLeg',(1,0,0),thigh*(1-settle)-32*settle,rotation)
    rotate_bone('RightUpLeg',(1,0,0),thigh*.72*(1-settle)+5*settle,rotation)
    rotate_bone('LeftLeg',(1,0,0),knee*(1-settle)+32*settle,rotation)
    rotate_bone('RightLeg',(1,0,0),knee*.72*(1-settle)+20*settle,rotation)
    rotate_bone('LeftArm',(0,1,0),left,rotation)
    rotate_bone('RightArm',(0,1,0),-right,rotation)
    rotate_bone('LeftForeArm',(1,0,0),elbow,rotation)
    rotate_bone('RightForeArm',(1,0,0),elbow*.85,rotation)
    # Let limbs settle into the floor plane, instead of retaining the lifted
    # hands and staggered legs of the standing Idle pose after the body lands.
    for name,child,direction in [
        ('LeftUpLeg','LeftLeg',(-.12,1,.10)),('LeftLeg','LeftFoot',(-.05,1,-.22)),
        ('RightUpLeg','RightLeg',(.10,1,-.16)),('RightLeg','RightFoot',(.04,1,-.16)),
        ('LeftArm','LeftForeArm',(-.7,.5,-.08)),('LeftForeArm','LeftHand',(-.55,.6,0)),
        ('RightArm','RightForeArm',(.7,.5,-.08)),('RightForeArm','RightHand',(.55,.6,0)),
    ]: settle_limb(name,child,direction,yaw,settle)
    # Bake contact against a flat floor. Runtime supplies an additional support
    # offset on uneven terrain, without changing the authored limb animation.
    correction = .006 - minimum_height()
    hips.matrix = rig.matrix_world.inverted() @ Matrix.Translation((0,0,correction)) @ rig.matrix_world @ hips.matrix
    bpy.context.view_layer.update()
    for p in rig.pose.bones:
        p.rotation_mode='QUATERNION'
        p.keyframe_insert('location',frame=frame,group=p.name)
        p.keyframe_insert('rotation_quaternion',frame=frame,group=p.name)
        p.keyframe_insert('scale',frame=frame,group=p.name)

# Linear sampled keys export exactly the poses seen in the editor.
for layer in death.layers:
    for strip in layer.strips:
        for channelbag in strip.channelbags:
            for curve in channelbag.fcurves:
                for key in curve.keyframe_points: key.interpolation='LINEAR'
slot=rig.animation_data.action_slot
rig.animation_data.action=None
track=rig.animation_data.nla_tracks.new();track.name='Death'
strip=track.strips.new('Death',0,death);strip.action_slot=slot
strip.extrapolation='NOTHING'
for obj in export_objects:
    if obj.animation_data:
        obj.animation_data.action=None
        for t in obj.animation_data.nla_tracks: t.mute=False
bpy.ops.object.select_all(action='DESELECT')
for obj in export_objects: obj.select_set(True)
bpy.context.view_layer.objects.active=rig
scene.frame_start=0;scene.frame_end=42;scene.frame_set(0)
bpy.ops.export_scene.gltf(filepath=str(MODELS/'soldier_animated.glb'),export_format='GLB',
    use_selection=True,export_yup=True,export_animations=True,export_animation_mode='NLA_TRACKS',
    export_force_sampling=True,export_frame_range=False)

# Make opening the Blender source immediately useful: only the Death action is
# active, with timeline markers for each part of the motion.
for obj in export_objects:
    if obj.animation_data:
        for t in obj.animation_data.nla_tracks: t.mute=True
rig.animation_data.action=death;rig.animation_data.action_slot=slot
for name,frame in [('HIT',4),('KNEES BUCKLE',9),('COLLAPSE',16),('GROUND CONTACT',25),('SETTLED',42)]:
    scene.timeline_markers.new(name,frame=frame)
scene.frame_set(0)

# Small Blender review renders show the complete body at successive times.
bpy.ops.mesh.primitive_plane_add(size=200,location=(0,0,-.008))
floor=bpy.context.object;floor.name='Preview floor (not exported)'
mat=bpy.data.materials.new('Preview floor');mat.diffuse_color=(.13,.17,.16,1);floor.data.materials.append(mat)
if scene.world is None: scene.world=bpy.data.worlds.new('Death preview world')
scene.world.color=(.17,.17,.17)
def look_at(obj,target): obj.rotation_euler=(Vector(target)-obj.location).to_track_quat('-Z','Y').to_euler()
for pos,power,size in [((2,3,5),500,4),((-3,-2,4),650,3)]:
    data=bpy.data.lights.new('Preview light','AREA');data.energy=power;data.shape='DISK';data.size=size
    obj=bpy.data.objects.new('Preview light',data);scene.collection.objects.link(obj);obj.location=pos;look_at(obj,(0,-.3,.7))
bpy.ops.object.camera_add(location=(3.6,2.9,2.0))
scene.camera=bpy.context.object;look_at(scene.camera,(0,-.35,.65))
scene.camera.data.type='ORTHO';scene.camera.data.ortho_scale=2.9
scene.render.engine='CYCLES';scene.cycles.samples=12;scene.cycles.use_denoising=True
scene.render.resolution_x=720;scene.render.resolution_y=540;scene.render.resolution_percentage=100
scene.render.image_settings.file_format='PNG'
# Save a useful editing view and a camera/light setup with the animation source.
bpy.ops.object.select_all(action='DESELECT');rig.select_set(True)
bpy.context.view_layer.objects.active=rig
for screen in bpy.data.screens:
    for area in screen.areas:
        if area.type=='VIEW_3D':
            area.spaces.active.region_3d.view_distance=3.5
            area.spaces.active.region_3d.view_location=(0,-.35,.8)
            area.spaces.active.region_3d.view_rotation=scene.camera.rotation_euler.to_quaternion()
            area.spaces.active.shading.color_type='TEXTURE'
bpy.ops.wm.save_as_mainfile(filepath=str(MODELS/'soldier_death.blend'))
for frame in (0,9,16,25,42):
    scene.frame_set(frame);scene.render.filepath=str(PREVIEW/f'death_{frame:02}.png')
    bpy.ops.render.render(write_still=True)
print('DEATH_ASSET_REPORT '+json.dumps({'clip':'Death','frames':43,'fps':24,'duration':42/24,
    'source':'soldier.glb','export':'soldier_animated.glb','blend':'soldier_death.blend'}))
