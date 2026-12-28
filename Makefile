CC       := gcc
CFLAGS   := -O2 -Wall -Wextra -std=gnu11 -pthread $(shell pkg-config --cflags libusb-1.0 sdl2 libavcodec libavutil libswscale)
LDFLAGS  := -pthread $(shell pkg-config --libs libusb-1.0 sdl2 libavcodec libavutil libswscale)

TARGET   := carplay_pc
SRCS     := src/main.c src/usb_ccpa.c src/protocol.c src/video_ff.c src/audio_sdl.c
OBJS     := $(SRCS:src/%.c=build/%.o)

.PHONY: all clean

all: $(TARGET)

build:
	mkdir -p build

build/%.o: src/%.c | build
	$(CC) $(CFLAGS) -c $< -o $@

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)

clean:
	rm -rf build $(TARGET)
