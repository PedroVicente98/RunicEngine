# REN-6 checkpoint 1's texture scene (step 7): every format of Godot's Image and every texture type Godot's texture
# storage takes, each on a quad that shows it unshaded. Renders it, saves the viewport as reference.png (and its raw
# pixels as reference.rgba), and writes scene.txt (the quad, the camera, the environment, each texture and each
# instance with its material) and textures.bin (each image's bytes as Godot holds them, mipmaps included, which the
# Runic test uploads unchanged). The compressed formats are Godot's compressors' output; the formats no compressor
# writes take the blocks of a format of the same block size (DXT3 takes DXT1's color blocks and the alpha in 4 bits),
# so their bytes are valid blocks of their own format.
extends SceneTree

const kFramesBeforeCapture := 8
const kSize := 24 # a multiple of every block side (4, 6 and 8)
const kColumns := 10
const kRows := 6
const kQuadSize := 0.9
const kFov := 30.0
const kDistance := 11.6
const kViewportHeight := 540
const kBackground := Color(0.2, 0.2, 0.2)
const kIntegerScale := 65535.0
const kMipmapsSize := 64
const kLevelColors: Array[Color] = [Color(0.9, 0.2, 0.2), Color(0.2, 0.8, 0.2), Color(0.2, 0.3, 0.9),
	Color(0.9, 0.8, 0.2), Color(0.8, 0.2, 0.8), Color(0.2, 0.8, 0.8), Color(0.95, 0.95, 0.95)]
const kArraySize := 16
const kArrayLayers := 3
const kCubeSize := 8
const kCubeFaces := 6
const kCubes := 2
const kVolumeSize := 8
const kVolumeDepth := 4
const kBc2BlockBytes := 16
const kBlockSide := 4

const kFormatNames: Array[String] = ["L8", "LA8", "R8", "RG8", "RGB8", "RGBA8", "RGBA4444", "RGB565", "RF", "RGF",
	"RGBF", "RGBAF", "RH", "RGH", "RGBH", "RGBAH", "RGBE9995", "DXT1", "DXT3", "DXT5", "RGTC_R", "RGTC_RG",
	"BPTC_RGBA", "BPTC_RGBF", "BPTC_RGBFU", "ETC", "ETC2_R11", "ETC2_R11S", "ETC2_RG11", "ETC2_RG11S", "ETC2_RGB8",
	"ETC2_RGBA8", "ETC2_RGB8A1", "ETC2_RA_AS_RG", "DXT5_RA_AS_RG", "ASTC_4x4", "ASTC_4x4_HDR", "ASTC_8x8",
	"ASTC_8x8_HDR", "R16", "RG16", "RGB16", "RGBA16", "R16I", "RG16I", "RGB16I", "RGBA16I", "ASTC_6x6",
	"ASTC_6x6_HDR"]

var frames := 0
var failed := false
var lines: PackedStringArray = []
var blob := PackedByteArray()
var root3d: Node3D
var quad := QuadMesh.new()
var cell := 0

func floats(values: Array) -> String:
	var parts: PackedStringArray = []
	for v in values:
		parts.append(String.num_scientific(v))
	return " ".join(parts)

func transform_values(t: Transform3D) -> Array:
	# Columns of the basis, then the origin.
	return [t.basis.x.x, t.basis.x.y, t.basis.x.z, t.basis.y.x, t.basis.y.y, t.basis.y.z,
		t.basis.z.x, t.basis.z.y, t.basis.z.z, t.origin.x, t.origin.y, t.origin.z]

# The source of every format's image: red grows to the right, green downwards (from -1 when signed), blue is a 3 x 3
# checker that does not line up with the compressors' blocks, alpha grows along a diagonal. scale multiplies every
# channel (the integer formats hold whole numbers).
func source_image(signed: bool, scale: float) -> Image:
	var image := Image.create_empty(kSize, kSize, false, Image.FORMAT_RGBAF)
	for y in kSize:
		for x in kSize:
			var red := float(x) / (kSize - 1)
			var green := float(y) / (kSize - 1)
			if signed:
				green = green * 2.0 - 1.0
			var blue := 0.25 if (floori(x / 3.0) + floori(y / 3.0)) % 2 == 0 else 0.75
			var alpha := float(x + kSize - 1 - y) / (2 * (kSize - 1))
			image.set_pixel(x, y, Color(red, green, blue, alpha) * scale)
	return image

func converted(source: Image, format: Image.Format) -> Image:
	var image := source.duplicate() as Image
	image.convert(format)
	return image

func compressed(source: Image, mode: Image.CompressMode, profile: Image.CompressProfile) -> Image:
	var image := source.duplicate() as Image
	if image.compress(mode, Image.COMPRESS_SOURCE_GENERIC, profile) != OK:
		push_error("compress failed: mode %d" % mode)
		failed = true
	return image

# The same bytes read as another format of the same block size.
func as_format(source: Image, format: Image.Format) -> Image:
	return Image.create_from_data(source.get_width(), source.get_height(), source.has_mipmaps(), format,
		source.get_data())

# BC2 (DXT3): each block's alpha in 4 bits (the texels in rows, two to a byte, the first in the low half), then the
# block's color as BC1 holds it.
func dxt3(color: Image, alpha_source: Image) -> Image:
	var colors := color.get_data()
	var blocks := PackedByteArray()
	var blocks_wide := floori(kSize / float(kBlockSide))
	for by in blocks_wide:
		for bx in blocks_wide:
			for pair in kBlockSide * kBlockSide / 2:
				var packed := 0
				for half in 2:
					var texel: int = pair * 2 + half
					var x: int = bx * kBlockSide + texel % kBlockSide
					var y: int = by * kBlockSide + floori(texel / float(kBlockSide))
					packed |= roundi(alpha_source.get_pixel(x, y).a * 15.0) << (4 * half)
				blocks.append(packed)
			var block: int = (by * blocks_wide + bx) * (kBc2BlockBytes / 2)
			blocks.append_array(colors.slice(block, block + kBc2BlockBytes / 2))
	return Image.create_from_data(kSize, kSize, false, Image.FORMAT_DXT3, blocks)

# Writes a texture's line: its kind, format, size and the place of each image's bytes in textures.bin.
func record_texture(name: String, kind: String, images: Array[Image], depth: int) -> void:
	var first := images[0]
	var places: PackedStringArray = []
	for image in images:
		places.append("%d %d" % [blob.size(), image.get_data().size()])
		blob.append_array(image.get_data())
	lines.append("texture %s kind %s format %d %s size %d %d %d mipmaps %d images %d %s" % [name, kind,
		first.get_format(), kFormatNames[first.get_format()], first.get_width(), first.get_height(), depth,
		1 if first.has_mipmaps() else 0, images.size(), " ".join(places)])

# A quad in the next cell of the grid, with a material of shader_file; textures maps a sampler to [the texture's
# name, the texture], numbers a uniform to its value.
func place(name: String, shader_file: String, textures: Dictionary, numbers: Dictionary) -> void:
	var material := ShaderMaterial.new()
	material.shader = load("res://" + shader_file)
	var instance := MeshInstance3D.new()
	instance.mesh = quad
	instance.material_override = material
	var column := cell % kColumns
	var row := floori(cell / float(kColumns))
	instance.position = Vector3(column - (kColumns - 1) / 2.0, (kRows - 1) / 2.0 - row, 0.0)
	root3d.add_child(instance)
	lines.append("instance %s shader %s transform %s" % [name, shader_file,
		floats(transform_values(instance.transform))])
	for parameter in textures:
		material.set_shader_parameter(parameter, textures[parameter][1])
		lines.append("parameter %s texture %s" % [parameter, textures[parameter][0]])
	for parameter in numbers:
		material.set_shader_parameter(parameter, numbers[parameter])
		lines.append("parameter %s float %s" % [parameter, floats([numbers[parameter]])])
	cell += 1

func format_images() -> Dictionary:
	var source := source_image(false, 1.0)
	var images := {}
	for format in [Image.FORMAT_L8, Image.FORMAT_LA8, Image.FORMAT_R8, Image.FORMAT_RG8, Image.FORMAT_RGB8,
			Image.FORMAT_RGBA8, Image.FORMAT_RGBA4444, Image.FORMAT_RGB565, Image.FORMAT_RF, Image.FORMAT_RGF,
			Image.FORMAT_RGBF, Image.FORMAT_RGBAF, Image.FORMAT_RH, Image.FORMAT_RGH, Image.FORMAT_RGBH,
			Image.FORMAT_RGBAH, Image.FORMAT_RGBE9995, Image.FORMAT_R16, Image.FORMAT_RG16, Image.FORMAT_RGB16,
			Image.FORMAT_RGBA16]:
		images[format] = converted(source, format)
	var integers := source_image(false, kIntegerScale)
	for format in [Image.FORMAT_R16I, Image.FORMAT_RG16I, Image.FORMAT_RGB16I, Image.FORMAT_RGBA16I]:
		images[format] = converted(integers, format)
	var rgba8: Image = images[Image.FORMAT_RGBA8]
	var rgb8: Image = images[Image.FORMAT_RGB8]
	var r8: Image = images[Image.FORMAT_R8]
	var rg8: Image = images[Image.FORMAT_RG8]
	var half: Image = images[Image.FORMAT_RGBAH]
	var signed_half := converted(source_image(true, 1.0), Image.FORMAT_RGBAH)
	var automatic := Image.COMPRESS_PROFILE_AUTOMATIC

	images[Image.FORMAT_DXT1] = compressed(rgb8, Image.COMPRESS_S3TC, automatic)
	images[Image.FORMAT_DXT5] = compressed(rgba8, Image.COMPRESS_S3TC, automatic)
	images[Image.FORMAT_RGTC_R] = compressed(r8, Image.COMPRESS_S3TC, automatic)
	images[Image.FORMAT_RGTC_RG] = compressed(rg8, Image.COMPRESS_S3TC, automatic)
	images[Image.FORMAT_DXT3] = dxt3(images[Image.FORMAT_DXT1], rgba8)
	images[Image.FORMAT_BPTC_RGBA] = compressed(rgba8, Image.COMPRESS_BPTC, automatic)
	images[Image.FORMAT_BPTC_RGBFU] = compressed(half, Image.COMPRESS_BPTC, automatic)
	images[Image.FORMAT_BPTC_RGBF] = compressed(signed_half, Image.COMPRESS_BPTC, automatic)
	images[Image.FORMAT_ETC] = compressed(rgb8, Image.COMPRESS_ETC, automatic)
	images[Image.FORMAT_ETC2_R11] = compressed(r8, Image.COMPRESS_ETC2, automatic)
	images[Image.FORMAT_ETC2_RG11] = compressed(rg8, Image.COMPRESS_ETC2, automatic)
	images[Image.FORMAT_ETC2_RGB8] = compressed(rgb8, Image.COMPRESS_ETC2, automatic)
	images[Image.FORMAT_ETC2_RGBA8] = compressed(rgba8, Image.COMPRESS_ETC2, automatic)
	images[Image.FORMAT_ETC2_R11S] = as_format(images[Image.FORMAT_ETC2_R11], Image.FORMAT_ETC2_R11S)
	images[Image.FORMAT_ETC2_RG11S] = as_format(images[Image.FORMAT_ETC2_RG11], Image.FORMAT_ETC2_RG11S)
	images[Image.FORMAT_ETC2_RGB8A1] = as_format(images[Image.FORMAT_ETC2_RGB8], Image.FORMAT_ETC2_RGB8A1)
	images[Image.FORMAT_ETC2_RA_AS_RG] = as_format(images[Image.FORMAT_ETC2_RGBA8], Image.FORMAT_ETC2_RA_AS_RG)
	images[Image.FORMAT_DXT5_RA_AS_RG] = as_format(images[Image.FORMAT_DXT5], Image.FORMAT_DXT5_RA_AS_RG)
	images[Image.FORMAT_ASTC_4x4] = compressed(rgba8, Image.COMPRESS_ASTC, Image.COMPRESS_PROFILE_MAX_QUALITY)
	images[Image.FORMAT_ASTC_6x6] = compressed(rgba8, Image.COMPRESS_ASTC, Image.COMPRESS_PROFILE_COMPRESSED)
	images[Image.FORMAT_ASTC_8x8] = compressed(rgba8, Image.COMPRESS_ASTC, Image.COMPRESS_PROFILE_MAX_COMPRESSION)
	images[Image.FORMAT_ASTC_4x4_HDR] = compressed(half, Image.COMPRESS_ASTC, Image.COMPRESS_PROFILE_MAX_QUALITY)
	images[Image.FORMAT_ASTC_6x6_HDR] = compressed(half, Image.COMPRESS_ASTC, Image.COMPRESS_PROFILE_COMPRESSED)
	images[Image.FORMAT_ASTC_8x8_HDR] = compressed(half, Image.COMPRESS_ASTC,
		Image.COMPRESS_PROFILE_MAX_COMPRESSION)
	for format in images:
		if images[format].get_format() != format:
			push_error("%s came out as %s" % [kFormatNames[format], kFormatNames[images[format].get_format()]])
			failed = true
	return images

func solid_levels() -> Image:
	var data := PackedByteArray()
	var side := kMipmapsSize
	for color in kLevelColors:
		for i in side * side:
			data.append_array([color.r8, color.g8, color.b8, 255])
		side = maxi(floori(side / 2.0), 1)
	return Image.create_from_data(kMipmapsSize, kMipmapsSize, true, Image.FORMAT_RGBA8, data)

# A gradient image: red grows to the right, green downwards, blue is the given value.
func gradient(side: int, blue: float) -> Image:
	var image := Image.create_empty(side, side, false, Image.FORMAT_RGBA8)
	for y in side:
		for x in side:
			image.set_pixel(x, y, Color(float(x) / (side - 1), float(y) / (side - 1), blue))
	return image

func gradients(side: int, count: int) -> Array[Image]:
	var images: Array[Image] = []
	for i in count:
		images.append(gradient(side, float(i) / (count - 1)))
	return images

func _initialize() -> void:
	root3d = Node3D.new()
	root.add_child(root3d)
	quad.size = Vector2(kQuadSize, kQuadSize)
	lines.append("# Written by render.gd (Godot 4.8) with reference.png and textures.bin; read by " +
		"Tests/ReferenceSceneTests.cpp.")
	lines.append("viewport %d %d" % [ProjectSettings.get_setting("display/window/size/viewport_width"),
		ProjectSettings.get_setting("display/window/size/viewport_height")])

	var environment := Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.background_color = kBackground
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = Color(0, 0, 0)
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	var world := WorldEnvironment.new()
	world.environment = environment
	root3d.add_child(world)
	lines.append("environment background %s ambient %s ambient_energy %s tonemap linear exposure %s white %s" % [
		floats([kBackground.r, kBackground.g, kBackground.b]), floats([0, 0, 0]),
		floats([environment.ambient_light_energy]), floats([environment.tonemap_exposure]),
		floats([environment.tonemap_white])])

	var arrays := quad.surface_get_arrays(0)
	var positions: Array = []
	for v in arrays[Mesh.ARRAY_VERTEX]:
		positions.append_array([v.x, v.y, v.z])
	var normals: Array = []
	for v in arrays[Mesh.ARRAY_NORMAL]:
		normals.append_array([v.x, v.y, v.z])
	var uvs: Array = []
	for v in arrays[Mesh.ARRAY_TEX_UV]:
		uvs.append_array([v.x, v.y])
	var indices: PackedStringArray = []
	for i in arrays[Mesh.ARRAY_INDEX]:
		indices.append(str(i))
	lines.append("mesh quad")
	lines.append("positions %d %s" % [positions.size() / 3, floats(positions)])
	lines.append("normals %d %s" % [normals.size() / 3, floats(normals)])
	lines.append("tangents %d %s" % [Array(arrays[Mesh.ARRAY_TANGENT]).size() / 4,
		floats(Array(arrays[Mesh.ARRAY_TANGENT]))])
	lines.append("uvs %d %s" % [uvs.size() / 2, floats(uvs)])
	lines.append("indices %d %s" % [indices.size(), " ".join(indices)])

	var images := format_images()
	for format in Image.FORMAT_MAX:
		var image: Image = images[format]
		var name: String = kFormatNames[format]
		record_texture(name, "2d", [image], 1)
		var texture := ImageTexture.create_from_image(image)
		var is_integer := format >= Image.FORMAT_R16I and format <= Image.FORMAT_RGBA16I
		if is_integer:
			place(name, "show_int.gdshader", {"tex_int": [name, texture]}, {})
		else:
			place(name, "show_color.gdshader", {"tex_srgb": [name, texture], "tex_linear": [name, texture]}, {})

	var levels := solid_levels()
	record_texture("mipmaps", "2d", [levels], 1)
	var quad_pixels := kQuadSize * kViewportHeight / (2.0 * kDistance * tan(deg_to_rad(kFov / 2.0)))
	place("mipmaps", "show_mipmaps.gdshader", {"tex": ["mipmaps", ImageTexture.create_from_image(levels)]},
		{"scale_base": quad_pixels / kMipmapsSize})

	var layers := gradients(kArraySize, kArrayLayers)
	record_texture("array", "array", layers, kArrayLayers)
	var array := Texture2DArray.new()
	array.create_from_images(layers)
	place("array", "show_array.gdshader", {"tex": ["array", array]}, {})

	var faces := gradients(kCubeSize, kCubeFaces)
	record_texture("cube", "cube", faces, kCubeFaces)
	var cube := Cubemap.new()
	cube.create_from_images(faces)
	place("cube", "show_cube.gdshader", {"tex": ["cube", cube]}, {})

	var cube_layers := gradients(kCubeSize, kCubes * kCubeFaces)
	record_texture("cube_array", "cube_array", cube_layers, kCubes * kCubeFaces)
	var cube_array := CubemapArray.new()
	cube_array.create_from_images(cube_layers)
	place("cube_array", "show_cube_array.gdshader", {"tex": ["cube_array", cube_array]}, {})

	var slices := gradients(kVolumeSize, kVolumeDepth)
	record_texture("volume", "3d", slices, kVolumeDepth)
	var volume := ImageTexture3D.new()
	volume.create(Image.FORMAT_RGBA8, kVolumeSize, kVolumeSize, kVolumeDepth, false, slices)
	place("volume", "show_3d.gdshader", {"tex": ["volume", volume]}, {})

	var camera := Camera3D.new()
	camera.fov = kFov
	camera.near = 0.05
	camera.far = 100.0
	camera.position = Vector3(0, 0, kDistance)
	root3d.add_child(camera)
	camera.current = true
	lines.append("camera perspective fov %s near %s far %s transform %s" % [floats([camera.fov]),
		floats([camera.near]), floats([camera.far]), floats(transform_values(camera.transform))])

func _process(_delta: float) -> bool:
	frames += 1
	if failed:
		push_error("the scene was not written")
		quit(1)
		return true
	if frames == kFramesBeforeCapture:
		var output := OS.get_environment("RUNIC_REFERENCE_OUTPUT")
		var image := root.get_texture().get_image()
		image.convert(Image.FORMAT_RGBA8)
		image.save_png(output)
		# The same pixels unencoded, RGBA8 rows top to bottom, for the C++ test (no PNG decoder).
		var raw := FileAccess.open(output.get_basename() + ".rgba", FileAccess.WRITE)
		raw.store_buffer(image.get_data())
		raw.close()
		var bytes := FileAccess.open(output.get_base_dir().path_join("textures.bin"), FileAccess.WRITE)
		bytes.store_buffer(blob)
		bytes.close()
		var file := FileAccess.open(output.get_base_dir().path_join("scene.txt"), FileAccess.WRITE)
		file.store_string("\n".join(lines) + "\n")
		file.close()
		return true
	return false
