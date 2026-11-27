CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -g
INCLUDES = -Iinclude -Iref_vita3k/util/include -Iref_vita3k/gxm/include -Iref_vita3k/shader/include

CORE_SRCS = \
	src/frontend/cg_preprocessor.cpp \
	src/frontend/cg_lexer.cpp \
	src/frontend/cg_parser.cpp \
	src/frontend/cg_lower.cpp \
	src/backend/usse_encoder.cpp \
	src/backend/reg_alloc.cpp \
	src/backend/gxp_builder.cpp \
	src/abi/shacccg_api.cpp

REF_SRCS = \
	ref_vita3k/gxm/src/attributes.cpp \
	ref_vita3k/gxm/src/color.cpp \
	ref_vita3k/gxm/src/gxp.cpp \
	ref_vita3k/gxm/src/stream.cpp \
	ref_vita3k/gxm/src/textures.cpp \
	ref_vita3k/gxm/src/transfer.cpp \
	ref_vita3k/shader/src/usse_disasm.cpp

CLI_SRCS = src/cli/main.cpp

OBJS = $(patsubst %.cpp,build/%.o,$(CORE_SRCS) $(REF_SRCS) $(CLI_SRCS))
TARGET = build/shacc_compile_cli

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(OBJS)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -o $@ $^

build/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -c $< -o $@

test: $(TARGET)
	./$(TARGET) -vp -e main --disasm -o build/vitagl_2d_ui.gxp tests/real_world/vitagl_2d_ui.cg
	./$(TARGET) -vp -e main --disasm -o build/mvp_transform_v.gxp tests/real_world/mvp_transform_v.cg
	./$(TARGET) -fp -e main --disasm -o build/phong_lighting_f.gxp tests/real_world/phong_lighting_f.cg
	./$(TARGET) -fp -e main --disasm -o build/multitex_lightmap_f.gxp tests/real_world/multitex_lightmap_f.cg
	./$(TARGET) -fp -e main --disasm -o build/alpha_cutout_f.gxp tests/real_world/alpha_cutout_f.cg

clean:
	rm -rf build
