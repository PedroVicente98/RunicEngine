#[compute]
#version 450
#VERSION_DEFINES
layout(local_size_x = 1) in;
void main() {
    float value = engine_test_undeclared;
}
