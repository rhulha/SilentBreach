"""Author the visual-only Sable 12 game prop and export an engine-ready GLB.

Run with Blender --background --factory-startup --python tools/create_pistol.py.
Native axes: X right, Y toward muzzle, Z up. Dimensions are artist units/meters.
The GLB uses material colors and mesh normals; no external texture is required.
"""
from pathlib import Path
import json
import math
import bpy
import bmesh
from mathutils import Vector, Matrix

ROOT = Path(__file__).resolve().parents[1]
MODELS = ROOT / "models"
PREVIEW = MODELS / "previews"
PREVIEW.mkdir(parents=True, exist_ok=True)
bpy.ops.object.select_all(action="SELECT")
bpy.ops.object.delete(use_global=False)
bpy.context.preferences.filepaths.save_version = 0

asset = bpy.data.collections.new("SABLE 12 - editable weapon parts")
bpy.context.scene.collection.children.link(asset)

def material(name, color, metallic, roughness):
    mat = bpy.data.materials.new(name)
    mat.diffuse_color = (*color, 1)
    mat.use_nodes = True
    shader = mat.node_tree.nodes.get("Principled BSDF")
    shader.inputs["Base Color"].default_value = (*color, 1)
    shader.inputs["Metallic"].default_value = metallic
    shader.inputs["Roughness"].default_value = roughness
    return mat

slide = material("Graphite / machined slide", (.055, .066, .080), .8, .30)
polymer = material("Olive / molded frame", (.069, .082, .056), .05, .68)
rubber = material("Charcoal / grip inserts", (.021, .025, .024), .02, .83)
steel = material("Steel / exposed edges", (.17, .20, .23), .88, .28)
suppressor = material("Carbon / suppressor", (.033, .041, .048), .70, .45)
dark = material("Black / recessed details", (.009, .012, .014), .35, .55)
marking = material("Warm grey / engravings", (.40, .44, .39), .35, .50)
sight = material("Green / sight inserts", (.26, .82, .36), .05, .36)

def finish(obj, name, mat, bevel=0):
    obj.name = name
    for collection in list(obj.users_collection):
        collection.objects.unlink(obj)
    asset.objects.link(obj)
    obj.data.materials.clear()
    obj.data.materials.append(mat)
    if obj.type == 'MESH':
        editable = bmesh.new()
        editable.from_mesh(obj.data)
        bmesh.ops.recalc_face_normals(editable, faces=list(editable.faces))
        editable.to_mesh(obj.data)
        editable.free()
    if bevel:
        mod = obj.modifiers.new("Manufactured edge bevel", "BEVEL")
        mod.width = bevel
        mod.segments = 3
        mod.limit_method = 'ANGLE'
        mod.harden_normals = True
    if obj.type == 'MESH':
        mod = obj.modifiers.new("Face weighted normals", "WEIGHTED_NORMAL")
        mod.keep_sharp = True
        mod.weight = 40
    return obj

def box(name, location, size, mat, bevel=.001):
    bpy.ops.mesh.primitive_cube_add(size=1, location=location)
    obj = bpy.context.object
    obj.dimensions = size
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    return finish(obj, name, mat, bevel)

def profile(name, yz, half_width, mat, bevel=.001):
    n = len(yz)
    vertices = [(x,y,z) for x in (-half_width, half_width) for y,z in yz]
    faces = [tuple(range(n-1,-1,-1)), tuple(range(n,n*2))]
    faces += [(i,(i+1)%n,(i+1)%n+n,i+n) for i in range(n)]
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(vertices, [], faces)
    mesh.update()
    obj = bpy.data.objects.new(name, mesh)
    asset.objects.link(obj)
    bpy.context.view_layer.objects.active = obj
    obj.select_set(True)
    # Recalculate winding after authoring the extruded side silhouette.
    bpy.ops.object.mode_set(mode='EDIT')
    bpy.ops.mesh.select_all(action='SELECT')
    bpy.ops.mesh.normals_make_consistent(inside=False)
    bpy.ops.object.mode_set(mode='OBJECT')
    return finish(obj, name, mat, bevel)

def cylinder(name, location, radius, depth, mat, axis='Y', vertices=32, bevel=.0007):
    bpy.ops.mesh.primitive_cylinder_add(vertices=vertices, radius=radius, depth=depth, location=location)
    obj=bpy.context.object
    if axis=='Y': obj.rotation_euler[0]=math.pi/2
    if axis=='X': obj.rotation_euler[1]=math.pi/2
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    for face in obj.data.polygons:
        face.use_smooth = len(face.vertices)==4
    return finish(obj,name,mat,bevel)

def sleeve(name, y0, y1, radius, inner, mat):
    # Hollow visual muzzle rim; it contains no functional internal construction.
    count=40
    verts=[]
    for y,r in ((y0,radius),(y1,radius),(y0,inner),(y1,inner)):
        verts.extend((math.cos(i*math.tau/count)*r,y,.013+math.sin(i*math.tau/count)*r) for i in range(count))
    faces=[]
    for i in range(count):
        j=(i+1)%count
        faces.extend(((i,j,count+j,count+i),(2*count+i,3*count+i,3*count+j,2*count+j),
                      (i,2*count+i,2*count+j,j),(count+i,count+j,3*count+j,3*count+i)))
    mesh=bpy.data.meshes.new(name)
    mesh.from_pydata(verts,[],faces)
    mesh.update()
    obj=bpy.data.objects.new(name,mesh)
    asset.objects.link(obj)
    for i,p in enumerate(mesh.polygons): p.use_smooth=i%4<2
    return finish(obj,name,mat,.0005)

def label(name,text,location,size,side=1):
    bpy.ops.object.text_add(location=location)
    obj=bpy.context.object
    obj.data.body=text
    obj.data.size=size
    obj.data.extrude=.00004
    obj.data.space_character=1.1
    obj.rotation_euler=Matrix(((0,0,side),(side,0,0),(0,1,0))).to_euler()
    bpy.ops.object.convert(target='MESH')
    return finish(bpy.context.object,name,marking)

# Slide silhouette and the polymer frame are separately editable major forms.
profile("01 / beveled slide", [(-.003,.008),(.004,.032),(.014,.036),(.185,.036),
        (.205,.027),(.205,-.003),(.003,-.003)], .0165, slide, .0022)
profile("02 / polymer dust cover", [(-.011,-.008),(.193,-.008),(.198,-.023),
        (.153,-.035),(.071,-.034),(.040,-.020),(-.011,-.019)], .0170, polymer,.0025)
profile("03 / swept grip", [(.012,-.021),(.064,-.029),(.055,-.052),
        (.036,-.121),(.025,-.129),(-.015,-.129),(-.023,-.115),(.000,-.040)], .0175, polymer,.004)
box("04 / magazine base plate",(.0,.008,-.130),(.042,.055,.009),dark,.0022)
box("05 / backstrap",(0,-.004,-.079),(.029,.008,.072),rubber,.002)
box("06 / rear beavertail",(0,-.006,-.015),(.034,.027,.013),polymer,.003)

# Hollow angular trigger guard, with distinct inside and outside surfaces.
outer=[(.064,-.020),(.124,-.020),(.138,-.029),(.136,-.058),(.124,-.070),(.077,-.069),(.059,-.054),(.059,-.033)]
inner=[(.071,-.027),(.120,-.027),(.130,-.033),(.128,-.053),(.120,-.062),(.080,-.061),(.068,-.050),(.067,-.035)]
vertices=[(x,y,z) for x in (-.008,.008) for loop in (outer,inner) for y,z in loop]
faces=[]
for i in range(8):
    j=(i+1)%8
    faces += [(i,j,j+8,i+8),(16+i,24+i,24+j,16+j),
              (i,16+i,16+j,j),(8+i,8+j,24+j,24+i)]
mesh=bpy.data.meshes.new("Trigger guard ring")
mesh.from_pydata(vertices,[],faces); mesh.update()
obj=bpy.data.objects.new("07 / open trigger guard",mesh); asset.objects.link(obj)
finish(obj,obj.name,polymer,.0015)
profile("08 / trigger blade",[(.079,-.026),(.084,-.028),(.087,-.046),(.093,-.053),
        (.089,-.056),(.081,-.049),(.076,-.030)],.004,steel,.0009)
box("09 / trigger insert",(0,.083,-.035),(.002,.003,.016),dark,.0005)

# Grip inserts and raised stippling remain geometry in the color-only renderer.
for sign in (-1,1):
    panel=profile("Grip panel " + str(sign),[(.014,-.047),(.049,-.049),(.033,-.115),
                  (-.007,-.115)],.001,rubber,.001)
    panel.location.x=sign*.0178
    for row in range(11):
        z=-.050-row*.0056
        center=.030-(row*.0017)
        for col in range(6):
            y=center+(col-2.5)*.0042
            dot=box("Grip checkering",(sign*.0190,y,z),(.0014,.0023,.0023),polymer,.00045)
    # Machined rear serrations on both sides; separated ribs catch light.
    for i in range(9):
        rib=box("Slide rear serration",(sign*.0169,.013+i*.0053,.015),(.0015,.0018,.023),dark,.00035)
        rib.rotation_euler[0]=-.16
    for i in range(4):
        box("Slide front serration",(sign*.0168,.169+i*.005,.014),(.0012,.0014,.020),dark,.0003)
    for y,z in ((.039,-.035),(.023,-.109)):
        cylinder("Frame pin",(sign*.0186,y,z),.0026,.0012,steel,'X',16,.0003)
        box("Pin slot",(sign*.0193,y,z),(.0003,.003,.0005),dark,.0001)

# Readable exterior controls and chamber detail.
box("Ejection port shadow",(.0167,.112,.020),(.0007,.043,.016),dark,.001)
box("Exposed chamber",(.0172,.113,.019),(.0008,.029,.009),steel,.0007)
box("Top chamber recess",(.005,.112,.0362),(.019,.033,.0007),dark,.0007)
box("Top chamber steel",(.006,.113,.0367),(.012,.026,.0006),steel,.0004)
for sign in (-1,1):
    box("Slide catch",(sign*.0195,.058,-.014),(.003,.025,.006),steel,.001)
    box("Magazine release",(sign*.0195,.060,-.038),(.004,.009,.010),dark,.0012)
    for i in range(3):
        box("Control ridges",(sign*.0212,.050+i*.005,-.013),(.0006,.0016,.004),dark,.0002)
label("Left slide marking","SABLE / 12",(-.0170,.149,.011),.0042,-1)
label("Right slide marking","S12",(.0172,.072,.010),.004,1)

# Raised suppressor-height iron sights. Their top is the engine aim anchor.
box("Rear sight base",(0,.012,.039),(.028,.016,.006),dark,.001)
for sign in (-1,1):
    box("Rear sight notch",(sign*.0084,.012,.046),(.006,.013,.012),steel,.0007)
    cylinder("Rear sight dot",(sign*.0084,.0049,.046),.00125,.0007,sight,'Y',12,.0001)
box("Front sight post",(0,.183,.044),(.0045,.009,.016),steel,.0007)
box("Front sight green insert",(0,.1783,.048),(.0018,.0005,.004),sight,.0002)

# Silhouette-defining suppressor: collar, long tube, bands and hollow front lip.
cylinder("Barrel collar",(0,.211,.013),.011,.020,steel)
cylinder("Suppressor shoulder",(0,.224,.013),.017,.012,dark)
sleeve("Suppressor tube",.225,.365,.020,.007,suppressor)
for i,y in enumerate((.232,.238,.244,.333,.339,.345)):
    cylinder("Suppressor raised band " + str(i),(0,y,.013),.0208,.0026,slide,vertices=40,bevel=.0004)
sleeve("Suppressor muzzle rim",.363,.370,.0197,.0060,steel)
cylinder("Dark muzzle recess",(0,.361,.013),.0062,.002,dark,vertices=24,bevel=0)
for sign in (-1,1):
    # Small exterior identification strip; intentionally no construction detail.
    box("Suppressor ID strip",(sign*.0200,.288,.013),(.0006,.047,.005),dark,.0005)
label("Suppressor identifier","SABLE",(-.0204,.310,.010),.0034,-1)

# Apply the authored modifiers into evaluated copies only for export, leaving
# original objects and bevels editable in the .blend source.
bpy.ops.object.select_all(action='DESELECT')
exports=bpy.data.collections.new("EXPORT - material batches")
bpy.context.scene.collection.children.link(exports)
depsgraph=bpy.context.evaluated_depsgraph_get()
by_material={}
for obj in list(asset.objects):
    evaluated=obj.evaluated_get(depsgraph)
    mesh=bpy.data.meshes.new_from_object(evaluated,depsgraph=depsgraph)
    copy=bpy.data.objects.new("export_"+obj.name,mesh)
    copy.matrix_world=obj.matrix_world.copy()
    exports.objects.link(copy)
    by_material.setdefault(obj.data.materials[0].name,[]).append(copy)
for name,objects in by_material.items():
    bpy.ops.object.select_all(action='DESELECT')
    for obj in objects: obj.select_set(True)
    bpy.context.view_layer.objects.active=objects[0]
    if len(objects) > 1: bpy.ops.object.join()
    bpy.context.object.name=name
bpy.ops.object.select_all(action='DESELECT')
for obj in exports.objects: obj.select_set(True)
bpy.ops.export_scene.gltf(filepath=str(MODELS/'suppressed_pistol.glb'),export_format='GLB',
                         use_selection=True,export_yup=True,export_apply=True,
                         export_materials='EXPORT',export_animations=False)
triangles=sum(sum(len(p.vertices)-2 for p in obj.data.polygons) for obj in exports.objects)
for obj in list(exports.objects): bpy.data.objects.remove(obj,do_unlink=True)
bpy.data.collections.remove(exports)

# A small studio setup in the editable source also generates a review image.
studio=bpy.data.collections.new("STUDIO - excluded from GLB")
bpy.context.scene.collection.children.link(studio)
def studio_object(obj):
    for c in list(obj.users_collection): c.objects.unlink(obj)
    studio.objects.link(obj)
    return obj
def point_at(obj,target): obj.rotation_euler=(Vector(target)-obj.location).to_track_quat('-Z','Y').to_euler()
def light(name,loc,power,size,color):
    data=bpy.data.lights.new(name,'AREA');data.energy=power;data.shape='DISK';data.size=size;data.color=color
    obj=bpy.data.objects.new(name,data);studio.objects.link(obj);obj.location=loc;point_at(obj,(0,.13,0))
light("Key softbox",(.35,-.1,.55),32,.5,(.82,.90,1))
light("Warm rim",(-.35,.38,.25),24,.35,(1,.81,.57))
light("Front fill",(.05,.5,.10),9,.28,(.70,.82,1))
bpy.ops.object.camera_add(location=(.56,.64,.31))
camera=studio_object(bpy.context.object);camera.name="Weapon review camera"
point_at(camera,(0,.12,-.033));camera.data.type='ORTHO';camera.data.ortho_scale=.51
scene=bpy.context.scene;scene.camera=camera
scene.world.color=(.10,.10,.10)
scene.render.engine='CYCLES';scene.cycles.samples=48
scene.cycles.use_denoising=True
scene.render.resolution_x=1600;scene.render.resolution_y=1100;scene.render.resolution_percentage=100
scene.render.image_settings.file_format='PNG'
scene.render.film_transparent=True
scene.view_settings.view_transform='AgX'
scene.render.filepath=str(PREVIEW/'suppressed_pistol.png')
# Default editing view uses material colors with cavity accents.
for area in bpy.context.screen.areas:
    if area.type=='VIEW_3D':
        area.spaces.active.shading.type='MATERIAL'
        area.spaces.active.region_3d.view_distance=.65
        area.spaces.active.region_3d.view_location=(0,.12,-.02)
bpy.ops.wm.save_as_mainfile(filepath=str(MODELS/'suppressed_pistol.blend'))
bpy.ops.render.render(write_still=True)
report={'name':'Sable 12 suppressed pistol','triangles':triangles,'materials':len(by_material),
        'editable_parts':len(asset.objects),'axes':'Blender X right, Y forward, Z up',
        'sight_top':.052,'muzzle_forward':.370,'bore_height':.013}
(MODELS/'suppressed_pistol.asset.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
print('WEAPON_ASSET_REPORT '+json.dumps(report))
