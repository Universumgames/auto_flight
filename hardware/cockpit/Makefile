# Cockpit build helpers
#
#   make            regenerate the PCB mounting-hole library (only if the board
#                   or the script changed since the last run)
#   make mounts     same as above
#   make -B mounts  force regeneration
#   make clean      remove generated files
#
# Overrides, e.g.:  make PCB=path/to/board.kicad_pcb MOUNT_ARGS="--boss-h 6"

PYTHON     ?= python3
PCB        ?= ../circuits/plane_pcb/plane_pcb.kicad_pcb
MOUNT_ARGS ?=

MOUNTS := plane_pcb_mounts.generated.scad

.PHONY: all mounts clean

all: mounts

mounts: $(MOUNTS)

$(MOUNTS): $(PCB) scripts/pcb_mounts.py
	$(PYTHON) scripts/pcb_mounts.py $(PCB) -o $@ $(MOUNT_ARGS)

clean:
	rm -f $(MOUNTS)
