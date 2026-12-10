# Base station case build helpers
#
#   make            regenerate the PCB mounting-hole library, the port library
#                   (USB-C / antenna socket positions) and the PCB 3D model
#                   (only if the board or a script changed since the last run)
#   make mounts     only the mounting-hole library (cockpit's pcb_mounts.py)
#   make ports      only the port library (scripts/pcb_ports.py)
#   make -B mounts ports   force regeneration
#   make pcb3d      export the populated PCB as a 3D model (kicad-cli) for the
#                   assembly preview (part = "assembly")
#   make stl        export the print pieces in print orientation to stl/:
#                   base.stl (upright) and lid.stl (upside down, plate on the bed)
#   make clean      remove generated files
#
# Overrides, e.g.:  make PCB=path/to/board.kicad_pcb MOUNT_ARGS="--boss-h 6"
#                   make stl INSERT_LEN=6     (heat-set insert length in mm;
#                   default 7; the bosses grow so the pocket keeps its floor)
# Changing INSERT_LEN, FLOOR_T or MOUNT_ARGS regenerates the library by itself.
# FLOOR_T must match floor_t in base_station_case.scad (floor check of the
# insert pockets).

PYTHON     ?= python3
OPENSCAD   ?= openscad
KICAD_CLI  ?= kicad-cli
PCB        ?= ../circuits/plane_pcb/plane_pcb.kicad_pcb
MOUNT_ARGS ?=
INSERT_LEN ?= 7
FLOOR_T    ?= 3

MOUNT_SCRIPT := ../cockpit/scripts/pcb_mounts.py
PORT_SCRIPT  := scripts/pcb_ports.py
MODEL  := base_station_case.scad
MOUNTS := plane_pcb_mounts.generated.scad
PORTS  := plane_pcb_ports.generated.scad
PCB3D  := plane_pcb.generated.stl
STLDIR := stl
PCB_MODELS := $(wildcard ../circuits/kicad_libs/auto_flight.3dshapes/*.step)

# remember the generator options; when they change the library is removed so
# it is regenerated (independent of timestamp resolution)
MOUNT_OPTS := --insert-len $(INSERT_LEN) --plate-t $(FLOOR_T) $(MOUNT_ARGS)
ARGS_STAMP := .mounts.args
$(shell echo '$(MOUNT_OPTS)' | cmp -s - $(ARGS_STAMP) || \
         { echo '$(MOUNT_OPTS)' > $(ARGS_STAMP); rm -f $(MOUNTS); })

.PHONY: all mounts ports pcb3d stl clean

all: mounts ports pcb3d

mounts: $(MOUNTS)

ports: $(PORTS)

pcb3d: $(PCB3D)

$(MOUNTS): $(PCB) $(MOUNT_SCRIPT) $(ARGS_STAMP)
	$(PYTHON) $(MOUNT_SCRIPT) $(PCB) -o $@ $(MOUNT_OPTS)

# the port script uses the mount script's KiCad parser
$(PORTS): $(PCB) $(PORT_SCRIPT) $(MOUNT_SCRIPT)
	$(PYTHON) $(PORT_SCRIPT) $(PCB) -o $@

# no origin option: KiCad page coordinates (Y flipped); pcb_model() in the
# mounts library shifts it onto the holes
$(PCB3D): $(PCB) $(PCB_MODELS)
	$(KICAD_CLI) pcb export stl -f -o $@ $(PCB)

stl: $(STLDIR)/base.stl $(STLDIR)/lid.stl

$(STLDIR)/%.stl: $(MODEL) $(MOUNTS) $(PORTS)
	@mkdir -p $(STLDIR)
	$(OPENSCAD) -D 'part="$*"' -D print_orientation=true -o $@ $(MODEL)

clean:
	rm -rf $(MOUNTS) $(PORTS) $(PCB3D) $(STLDIR) $(ARGS_STAMP)
