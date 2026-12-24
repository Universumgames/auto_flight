# Camera mount (OV5640 module held by its lens barrel, heatsink on the back)
# build helpers. Hardware: M3 only, see the header of camera_mount.scad.
#
#   make        export stl/base.stl and stl/cradle.stl (both cradle halves)
#               in print orientation
#   make clean  remove the stl files
#
# Overrides go straight to OpenSCAD, e.g. for a curved fuselage of 30 mm
# radius, wider zip ties or 8 mm screws:
#   make SCAD_ARGS="-D skin_radius=30 -D tie_w=7.8 -D screw_l=8"

OPENSCAD  ?= openscad
SCAD_ARGS ?=
MODEL     := camera_mount.scad
STLDIR    := stl

.PHONY: all clean
all: $(STLDIR)/base.stl $(STLDIR)/cradle.stl

$(STLDIR)/%.stl: $(MODEL)
	@mkdir -p $(STLDIR)
	$(OPENSCAD) -D 'part="$*"' $(SCAD_ARGS) -o $@ $(MODEL)

clean:
	rm -rf $(STLDIR)
