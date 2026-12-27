PROG = dragon_game
SRCS = main.c game.c audio.c wav.c lights.c sound.c cJSON.c http.c settings.c files.c device.c vapix.c \
       axevents.c engine/mqtt_client.c engine/certs.c engine/event_log.c

PKGS = glib-2.0 gio-2.0 axevent
CFLAGS += $(shell pkg-config --cflags $(PKGS))
# PipeWire is loaded at run time: only its headers are needed here.
CFLAGS += $(shell pkg-config --cflags libpipewire-0.3)
CFLAGS += -std=gnu11 -O2 -Wall -Wextra -Wno-missing-field-initializers -fstack-protector-strong
CFLAGS += -DGLIB_VERSION_MIN_REQUIRED=GLIB_VERSION_2_66 -DGLIB_VERSION_MAX_ALLOWED=GLIB_VERSION_2_66
LDLIBS += $(shell pkg-config --libs $(PKGS)) -laxparameter -lcurl -lssl -lcrypto -lpthread -ldl -lm
LDFLAGS += -s -Wl,-z,relro,-z,now

$(PROG): $(SRCS)
	$(CC) $(CFLAGS) $(LDFLAGS) $^ $(LDLIBS) -o $@

clean:
	rm -f $(PROG) *.eap *_LICENSE.txt package.conf* param.conf
