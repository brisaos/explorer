BRISA_OS_DIR ?= ../../os
OS_BUILD     ?= $(BRISA_OS_DIR)/build
BUILD_DIR    ?= build

MUSL_CXX := REALGCC=g++ musl-gcc
CXXFLAGS := -std=c++17 -fno-exceptions -fno-rtti -nostdinc++ -Wall -Wextra -Werror -O2 -ffunction-sections -fdata-sections

INC_FLAGS := -isystem $(OS_BUILD)/uapi \
             -isystem $(OS_BUILD)/freetype/include \
             -isystem $(OS_BUILD)/harfbuzz/include \
             -isystem $(OS_BUILD)/imagelibs/include \
             -isystem $(OS_BUILD)/wayland/include \
             -isystem $(OS_BUILD)/protocols \
             -isystem $(OS_BUILD)/xkbcommon/include \
             -I$(BRISA_OS_DIR)/src/gfx \
             -I$(BRISA_OS_DIR)/src/ui \
             -Isrc

GFX_OBJS := $(BUILD_DIR)/gfx_canvas.o $(BUILD_DIR)/gfx_text.o $(BUILD_DIR)/gfx_image.o
LIBS     := $(OS_BUILD)/libui.a \
            $(GFX_OBJS) \
            $(OS_BUILD)/protocols/libwl_protocols.a \
            $(OS_BUILD)/wayland/lib/libwayland-client.a \
            $(OS_BUILD)/wayland/lib/libffi.a \
            $(OS_BUILD)/xkbcommon/lib/libxkbcommon.a \
            $(OS_BUILD)/freetype/lib/libfreetype.a \
            $(OS_BUILD)/harfbuzz/lib/libharfbuzz.a \
            $(OS_BUILD)/imagelibs/lib/libplutosvg.a \
            $(OS_BUILD)/imagelibs/lib/libplutovg.a \
            $(OS_BUILD)/imagelibs/lib/libpng.a \
            $(OS_BUILD)/imagelibs/lib/libz.a \
            $(OS_BUILD)/imagelibs/lib/libjpeg.a \
            -lm

SRCS := src/fs_model.cpp src/trash.cpp src/drives.cpp src/assoc.cpp src/search.cpp src/file_ops.cpp src/nav_chrome.cpp src/sidebar.cpp src/file_pane.cpp src/status_bar.cpp src/fkey_bar.cpp src/main.cpp
OBJS := $(BUILD_DIR)/fs_model.o $(BUILD_DIR)/trash.o $(BUILD_DIR)/drives.o $(BUILD_DIR)/assoc.o $(BUILD_DIR)/search.o $(BUILD_DIR)/file_ops.o $(BUILD_DIR)/nav_chrome.o $(BUILD_DIR)/sidebar.o $(BUILD_DIR)/file_pane.o $(BUILD_DIR)/status_bar.o $(BUILD_DIR)/fkey_bar.o $(BUILD_DIR)/main.o

.PHONY: all unit-test check install clean

all: $(BUILD_DIR)/explorer

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/gfx_%.o: $(BRISA_OS_DIR)/src/gfx/%.cpp | $(BUILD_DIR)
	$(MUSL_CXX) $(CXXFLAGS) $(INC_FLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: src/%.cpp | $(BUILD_DIR)
	$(MUSL_CXX) $(CXXFLAGS) $(INC_FLAGS) -c $< -o $@

$(BUILD_DIR)/explorer: $(OBJS) $(GFX_OBJS) $(OS_BUILD)/libui.a
	$(MUSL_CXX) -static $(CXXFLAGS) -Wl,--gc-sections $(OBJS) $(LIBS) -o $@

install: all
	mkdir -p $(DESTDIR)/bin $(DESTDIR)/usr/share/apps
	cp $(BUILD_DIR)/explorer $(DESTDIR)/bin/explorer
	chmod 0755 $(DESTDIR)/bin/explorer
	cp share/apps/explorer.app $(DESTDIR)/usr/share/apps/explorer.app
	chmod 0644 $(DESTDIR)/usr/share/apps/explorer.app

unit-test: $(BUILD_DIR)/test_explorer
	$(abspath $(BUILD_DIR))/test_explorer

$(BUILD_DIR)/test_explorer: tests/test_explorer.cpp $(BUILD_DIR)/fs_model.o $(BUILD_DIR)/trash.o $(BUILD_DIR)/drives.o $(BUILD_DIR)/assoc.o $(BUILD_DIR)/search.o $(BUILD_DIR)/file_ops.o $(BUILD_DIR)/nav_chrome.o $(BUILD_DIR)/sidebar.o $(BUILD_DIR)/file_pane.o $(BUILD_DIR)/status_bar.o $(BUILD_DIR)/fkey_bar.o $(GFX_OBJS) $(OS_BUILD)/libui.a | $(BUILD_DIR)
	$(MUSL_CXX) -static $(CXXFLAGS) -Wl,--gc-sections $(INC_FLAGS) \
		tests/test_explorer.cpp $(BUILD_DIR)/fs_model.o $(BUILD_DIR)/trash.o $(BUILD_DIR)/drives.o $(BUILD_DIR)/assoc.o $(BUILD_DIR)/search.o $(BUILD_DIR)/file_ops.o $(BUILD_DIR)/nav_chrome.o $(BUILD_DIR)/sidebar.o $(BUILD_DIR)/file_pane.o $(BUILD_DIR)/status_bar.o $(BUILD_DIR)/fkey_bar.o $(LIBS) -o $@

check:
	for f in $(SRCS) tests/test_explorer.cpp; do \
		$(MUSL_CXX) $(CXXFLAGS) $(INC_FLAGS) -c "$$f" -o /dev/null || exit 1; \
	done

clean:
	rm -rf $(BUILD_DIR)