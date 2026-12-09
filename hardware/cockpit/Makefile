# Cockpit build helpers
#
#   make            regenerate the PCB mounting-hole library and the PCB 3D model
#                   (only if the board or the script changed since the last run)
#   make mounts     same as above
#   make -B mounts  force regeneration
#   make stl        export every print piece (flat skin panels, floor segments,
#                   nose cap, nose tab, cross rib bracket) in print orientation to stl/, plus the
#                   populated PCB as stl/plane_pcb.stl for a test-fit print
#                   (only pieces whose inputs changed)
#   make pcbstl     only the PCB test-fit model stl/plane_pcb.stl
#   make pcb3d      export the populated PCB as a 3D model (kicad-cli) for the
#                   assembly preview (part = "assembly")
#   make clean      remove generated files
#
# Overrides, e.g.:  make PCB=path/to/board.kicad_pcb MOUNT_ARGS="--boss-h 6"
#                   make stl INSERT_LEN=5     (heat-set insert length in mm;
#                   default 6, whose pockets also take 5 mm inserts)
# Changing INSERT_LEN or MOUNT_ARGS regenerates the library by itself.

PYTHON     ?= python3
OPENSCAD   ?= openscad
KICAD_CLI  ?= kicad-cli
PCB        ?= ../circuits/plane_pcb/plane_pcb.kicad_pcb
MOUNT_ARGS ?=
INSERT_LEN ?= 6

MODEL  := cockpit_clone.scad
MOUNTS := plane_pcb_mounts.generated.scad
PCB3D  := plane_pcb.generated.stl
STLDIR := stl
PCBSTL := $(STLDIR)/plane_pcb.stl
# the board's own 3D models (module STEP files): a regenerated model also
# re-exports the PCB
PCB_MODELS := $(wildcard ../circuits/kicad_libs/auto_flight.3dshapes/*.step)

# remember the generator options; when they change the library is removed so
# it is regenerated (independent of timestamp resolution)
MOUNT_OPTS := --insert-len $(INSERT_LEN) $(MOUNT_ARGS)
ARGS_STAMP := .mounts.args
$(shell echo '$(MOUNT_OPTS)' | cmp -s - $(ARGS_STAMP) || \
         { echo '$(MOUNT_OPTS)' > $(ARGS_STAMP); rm -f $(MOUNTS); })

.PHONY: all mounts pcb3d pcbstl stl clean

all: mounts pcb3d

mounts: $(MOUNTS)

pcb3d: $(PCB3D)

pcbstl: $(PCBSTL)

# no origin option: KiCad page coordinates (Y flipped); pcb_model() in the
# generated library shifts it onto the holes
$(PCB3D): $(PCB) $(PCB_MODELS)
	$(KICAD_CLI) pcb export stl -f -o $@ $(PCB)

# board plus all module models (sockets, Heltec, Nano, breakouts) for printing
# a dummy PCB to test-fit the cockpit; the slicer places it, so the origin
# does not matter
$(PCBSTL): $(PCB) $(PCB_MODELS)
	@mkdir -p $(STLDIR)
	$(KICAD_CLI) pcb export stl -f --subst-models -o $@ $(PCB)

$(MOUNTS): $(PCB) scripts/pcb_mounts.py $(ARGS_STAMP)
	$(PYTHON) scripts/pcb_mounts.py $(PCB) -o $@ $(MOUNT_OPTS)

# segment counts come from the model itself (part = "info"), so changing
# skin_cuts / floor_cuts / nose_tab_mode needs no edit here
INFO = $(shell f=$$(mktemp -t cockpit_info).echo; \
          $(OPENSCAD) -D 'part="info"' -o $$f $(MODEL) >/dev/null 2>&1; \
          sed -n 's/.*SEGMENTS \([0-9]*\) \([0-9]*\) TAB \([0-9]\).*/\1 \2 \3/p' $$f; rm -f $$f)

stl: $(MOUNTS) $(PCBSTL)
	@$(MAKE) --no-print-directory pieces INFO_VALUES="$(INFO)"

# second stage, runs with the segment counts known
ifdef INFO_VALUES
N_SKIN  := $(word 1,$(INFO_VALUES))
N_FLOOR := $(word 2,$(INFO_VALUES))
HAS_TAB := $(word 3,$(INFO_VALUES))
PIECES  := $(foreach i,$(shell seq 1 $(N_SKIN)),$(STLDIR)/skin_$(i).stl) \
           $(foreach i,$(shell seq 1 $(N_FLOOR)),$(STLDIR)/floor_$(i).stl) \
           $(STLDIR)/cap.stl $(STLDIR)/bracket.stl \
           $(if $(filter 1,$(HAS_TAB)),$(STLDIR)/tab.stl)
.PHONY: pieces
pieces: $(PIECES)
endif

$(STLDIR)/skin_%.stl: $(MODEL) $(MOUNTS)
	@mkdir -p $(STLDIR)
	$(OPENSCAD) -D 'part="skin"' -D segment=$* -D print_orientation=true -o $@ $(MODEL)

$(STLDIR)/floor_%.stl: $(MODEL) $(MOUNTS)
	@mkdir -p $(STLDIR)
	$(OPENSCAD) -D 'part="floor"' -D segment=$* -D print_orientation=true -o $@ $(MODEL)

$(STLDIR)/cap.stl: $(MODEL) $(MOUNTS)
	@mkdir -p $(STLDIR)
	$(OPENSCAD) -D 'part="cap"' -D print_orientation=true -o $@ $(MODEL)

$(STLDIR)/bracket.stl: $(MODEL) $(MOUNTS)
	@mkdir -p $(STLDIR)
	$(OPENSCAD) -D 'part="bracket"' -D print_orientation=true -o $@ $(MODEL)

$(STLDIR)/tab.stl: $(MODEL) $(MOUNTS)
	@mkdir -p $(STLDIR)
	$(OPENSCAD) -D 'part="tab"' -D print_orientation=true -o $@ $(MODEL)

clean:
	rm -rf $(MOUNTS) $(PCB3D) $(STLDIR) $(ARGS_STAMP)
