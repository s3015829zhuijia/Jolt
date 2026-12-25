CC ?= cc
CFLAGS ?= -O2
WARNINGS := -Wall -Wextra -Wpedantic -Werror
CSTD := -std=c11 -D_DARWIN_C_SOURCE
FRAMEWORKS := -framework AppKit -framework CoreGraphics -framework CoreText -framework Foundation

BACKEND := 后端语言/解释器
BACKEND_SRC := $(BACKEND)/源代码
FRONTEND := 前端语言/浏览器
FRONTEND_SRC := $(FRONTEND)/源代码
JOLT := $(BACKEND)/jolt
JOLT_COMMAND := $(BACKEND)/Jolt.command
JOLT_APP := $(FRONTEND)/Jolt.app
INCLUDES := -I$(BACKEND_SRC) -I$(FRONTEND_SRC)

LIB_SRCS := $(BACKEND_SRC)/http.c $(BACKEND_SRC)/tui.c \
            $(BACKEND_SRC)/workbench.c $(BACKEND_SRC)/examples.c \
            $(BACKEND_SRC)/runtime.c $(BACKEND_SRC)/parser.c \
            $(BACKEND_SRC)/value.c $(BACKEND_SRC)/util.c
CLI_SRCS := $(BACKEND_SRC)/main.c $(FRONTEND_SRC)/gui.c $(LIB_SRCS)
APP_SRCS := $(FRONTEND_SRC)/gui_main.c $(FRONTEND_SRC)/gui.c $(LIB_SRCS)
HEADERS := $(wildcard $(BACKEND_SRC)/*.h) $(wildcard $(FRONTEND_SRC)/*.h)

.PHONY: all test interaction-test clean

all: $(JOLT) $(JOLT_COMMAND) $(JOLT_APP)

$(JOLT): $(CLI_SRCS) $(HEADERS)
	$(CC) $(CSTD) $(CFLAGS) $(WARNINGS) $(INCLUDES) $(CLI_SRCS) -lm $(FRAMEWORKS) -o $@

$(JOLT_COMMAND): $(JOLT)
	cp "$(JOLT)" "$(JOLT_COMMAND)"
	chmod +x "$(JOLT_COMMAND)"

$(JOLT_APP): $(APP_SRCS) $(HEADERS) $(FRONTEND_SRC)/Info.plist 示例/daten/zahlen.txt
	rm -rf "$(JOLT_APP)"
	mkdir -p "$(JOLT_APP)/Contents/MacOS" "$(JOLT_APP)/Contents/Resources/示例/daten"
	$(CC) $(CSTD) $(CFLAGS) $(WARNINGS) $(INCLUDES) $(APP_SRCS) -lm $(FRAMEWORKS) \
		-o "$(JOLT_APP)/Contents/MacOS/Jolt"
	cp "$(FRONTEND_SRC)/Info.plist" "$(JOLT_APP)/Contents/Info.plist"
	cp 示例/daten/zahlen.txt "$(JOLT_APP)/Contents/Resources/示例/daten/zahlen.txt"
	chmod +x "$(JOLT_APP)/Contents/MacOS/Jolt"

build/test_jolt: 测试/test_jolt.c $(FRONTEND_SRC)/gui.c $(LIB_SRCS) $(HEADERS)
	mkdir -p build
	$(CC) $(CSTD) -D_POSIX_C_SOURCE=200809L $(CFLAGS) $(WARNINGS) $(INCLUDES) \
		测试/test_jolt.c $(LIB_SRCS) -lm $(FRAMEWORKS) -o $@

build/test_native_events: 测试/test_native_events.c $(FRONTEND_SRC)/gui.c $(LIB_SRCS) $(HEADERS)
	mkdir -p build
	$(CC) $(CSTD) -DJOLT_NATIVE_KEY_TEST $(CFLAGS) $(WARNINGS) $(INCLUDES) \
		测试/test_native_events.c $(LIB_SRCS) -lm $(FRAMEWORKS) -o $@

build/test_pty: 测试/test_pty.c $(BACKEND_SRC)/util.c $(BACKEND_SRC)/util.h
	mkdir -p build
	$(CC) $(CSTD) $(CFLAGS) $(WARNINGS) 测试/test_pty.c \
		$(BACKEND_SRC)/util.c -o $@

build/test_native_launch: 测试/test_native_launch.c
	mkdir -p build
	$(CC) $(CSTD) $(CFLAGS) $(WARNINGS) 测试/test_native_launch.c \
		-framework CoreGraphics -framework CoreFoundation -o $@

test: all build/test_jolt
	./build/test_jolt

interaction-test: all build/test_jolt build/test_native_events build/test_pty build/test_native_launch
	./build/test_jolt
	./build/test_native_events
	./build/test_pty
	./build/test_native_launch

clean:
	rm -rf build "$(JOLT)" "$(JOLT_COMMAND)" "$(JOLT_APP)"
