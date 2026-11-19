IMAGE_DIR := $(or $(TMPDIR),/tmp)
OPEN      := $(if $(filter Darwin,$(shell uname -s)),open,xdg-open)

.PHONY: decode_jpeg

# Decode a JPEG printed by the `capture` / `infer -i` CLI commands. Paste the base64 (the BEGIN/END marker lines
# may be included), input ends at the END marker or Ctrl-D. The image is saved to the temp dir and opened.
decode_jpeg:
	@out="$(IMAGE_DIR)/frame_$$(date +%Y%m%d_%H%M%S).jpg"; \
	echo "Paste the base64 JPEG, finish with the -----END JPEG----- line or Ctrl-D:"; \
	awk '/-----END JPEG-----/ { exit } !/-----BEGIN JPEG-----/ { print }' \
		| tr -cd 'A-Za-z0-9+/=' \
		| base64 --decode > "$$out" \
		|| { echo "Failed to decode the base64 input"; rm -f "$$out"; exit 1; }; \
	echo "Saved $$out ($$(file -b "$$out"))"; \
	$(OPEN) "$$out"
