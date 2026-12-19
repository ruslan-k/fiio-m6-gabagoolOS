# LVGL graphics library for the GabagoolOS interface (MIT licence, see LICENCE.txt)
LVGLLIB_DIR := $(ROOTDIR)/lib/lvgl
LVGLLIB_SRC := $(shell find $(LVGLLIB_DIR)/src -name '*.c' -not -path '*/drivers/*' -not -path '*/libs/thorvg/*' | sort)
ifneq (,$(findstring FIIO_M6_LINUX,$(TARGET)))
ifeq (,$(findstring SIMULATOR,$(EXTRA_DEFINES) $(GCCOPTS)))
LVGLLIB_ASM := $(LVGLLIB_DIR)/src/draw/sw/blend/neon/lv_blend_neon.S
else
LVGLLIB_ASM :=
endif
else
LVGLLIB_ASM :=
endif
LVGLLIB_OBJ := $(call c2obj, $(LVGLLIB_SRC) $(LVGLLIB_ASM))
LVGLLIB := $(BUILDDIR)/lib/liblvgl.a
LVGL_CFLAGS := -DLV_CONF_INCLUDE_SIMPLE -I$(LVGLLIB_DIR) -I$(ROOTDIR)/apps/sloppy

INCLUDES += -I$(LVGLLIB_DIR) -I$(ROOTDIR)/apps/sloppy
DEFINES += -DLV_CONF_INCLUDE_SIMPLE
CORE_LIBS += $(LVGLLIB)

$(BUILDDIR)/lib/lvgl/%.o: $(LVGLLIB_DIR)/%.c
	$(SILENT)mkdir -p $(dir $@)
	$(call PRINTS,CC $(subst $(ROOTDIR)/,,$<))$(CC) $(GCCOPTS) $(TARGET) $(EXTRA_DEFINES) -w -O2 $(LVGL_CFLAGS) -c $< -o $@

$(BUILDDIR)/lib/lvgl/%.o: $(LVGLLIB_DIR)/%.S
	$(SILENT)mkdir -p $(dir $@)
	$(call PRINTS,AS $(subst $(ROOTDIR)/,,$<))$(CC) $(GCCOPTS) $(TARGET) $(EXTRA_DEFINES) -w $(LVGL_CFLAGS) -D__ASSEMBLY__ -c $< -o $@

$(LVGLLIB_OBJ): $(ROOTDIR)/apps/sloppy/lv_conf.h

$(LVGLLIB): $(LVGLLIB_OBJ)
	$(SILENT)$(shell rm -f $@)
	$(call PRINTS,AR $(@F))$(AR) rcs $@ $^ >/dev/null
