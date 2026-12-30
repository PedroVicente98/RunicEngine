# The shader preprocessor's conditions' reference (REN-6 checkpoint 1, step 7, part 3): for each line of
# conditions.txt, a spatial shader whose #if (and, in a second shader, #elif) takes that condition, given to a Shader
# resource; the code the resource hands the RenderingServer (shader_get_code) is the preprocessed code, or the code as
# written when the preprocessor failed (Shader::set_code keeps it then). Writes conditions_reference.txt, which
# Tests/ShaderPreprocessorTests.cpp reads: per condition, the condition, then each shader's code as the server has it,
# each line prefixed with "| ". The macros A (3), F(x) ((x) * 2) and EMPTY are defined before the condition; B is not.
# Godot prints errors while it runs: the evaluators' (a number too large, a division by zero) and the server's, which
# compiles each shader and refuses those a failed condition leaves with their directives.
extends SceneTree

const kReference := "res://conditions_reference.txt"
const kConditions := "res://conditions.txt"

func shader_code(condition: String, as_elif: bool) -> String:
	var code := "shader_type spatial;\n#define A 3\n#define F(x) ((x) * 2)\n#define EMPTY\n"
	if as_elif:
		code += "#if 0\nconst int BRANCH = 0;\n#elif " + condition + "\n"
	else:
		code += "#if " + condition + "\n"
	code += "const int BRANCH = 1;\n#else\nconst int BRANCH = 2;\n#endif\n"
	return code

func server_code(code: String) -> String:
	var shader := Shader.new()
	shader.code = code
	var text := RenderingServer.shader_get_code(shader.get_rid())
	return text

func _initialize() -> void:
	var conditions := FileAccess.get_file_as_string(kConditions).split("\n", false)
	var lines: PackedStringArray = []
	for condition in conditions:
		lines.append("condition " + condition)
		for as_elif in [false, true]:
			lines.append("elif" if as_elif else "if")
			for line in server_code(shader_code(condition, as_elif)).split("\n"):
				lines.append("| " + line)
	var output := FileAccess.open(kReference, FileAccess.WRITE)
	output.store_string("\n".join(lines) + "\n")
	output.close()
	quit()
