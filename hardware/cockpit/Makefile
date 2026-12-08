# Cockpit build helpers
#
#   make            regenerate the PCB mounting-hole library (only if the board
#                   or the script changed since the last run)
#   make mounts     same as above
#   make -B mounts  force regeneration
#   make stl        export every print piece (flat skin panels, floor segments,
#                   nose cap, nose tab) in print orientation to stl/ (only
#                   pieces whose inputs changed)
#   make clean      remove generated files
#
# Overrides, e.g.:  make PCB=path/to/board.kicad_pcb MOUNT_ARGS="--boss-h 6"

PYTHON     ?= python3
OPENSCAD   ?= openscad
PCB        ?= ../circuits/plane_pcb/plane_pcb.kicad_pcb
MOUNT_ARGS ?=

MODEL  := cockpit_clone.scad
MOUNTS := plane_pcb_mounts.generated.scad
STLDIR := stl

.PHONY: all mounts stl clean

all: mounts

mounts: $(MOUNTS)

$(MOUNTS): $(PCB) scripts/pcb_mounts.py
	$(PYTHON) scripts/pcb_mounts.py $(PCB) -o $@ $(MOUNT_ARGS)

# segment counts come from the model itself (part = "info"), so changing
# skin_cuts / floor_cuts / nose_tab_mode needs no edit here
INFO = $(shell f=$$(mktemp -t cockpit_info).echo; \
          $(OPENSCAD) -D 'part="info"' -o $$f $(MODEL) >/dev/null 2>&1; \
          sed -n 's/.*SEGMENTS \([0-9]*\) \([0-9]*\) TAB \([0-9]\).*/\1 \2 \3/p' $$f; rm -f $$f)

stl: $(MOUNTS)
	@$(MAKE) --no-print-directory pieces INFO_VALUES="$(INFO)"

# second stage, runs with the segment counts known
ifdef INFO_VALUES
N_SKIN  := $(word 1,$(INFO_VALUES))
N_FLOOR := $(word 2,$(INFO_VALUES))
HAS_TAB := $(word 3,$(INFO_VALUES))
PIECES  := $(foreach i,$(shell seq 1 $(N_SKIN)),$(STLDIR)/skin_$(i).stl) \
           $(foreach i,$(shell seq 1 $(N_FLOOR)),$(STLDIR)/floor_$(i).stl) \
           $(STLDIR)/cap.stl $(if $(filter 1,$(HAS_TAB)),$(STLDIR)/tab.stl)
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

$(STLDIR)/tab.stl: $(MODEL) $(MOUNTS)
	@mkdir -p $(STLDIR)
	$(OPENSCAD) -D 'part="tab"' -D print_orientation=true -o $@ $(MODEL)

clean:
	rm -rf $(MOUNTS) $(STLDIR)
