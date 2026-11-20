IMAGE_DIR := $(or $(TMPDIR),/tmp)
OPEN      := $(if $(filter Darwin,$(shell uname -s)),open,xdg-open)

.PHONY: decode_jpeg encode_jpeg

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

# Encode a JPEG for the `infer_b64` CLI command and copy it to the clipboard (stdout if neither pbcopy nor xclip
# exists), e.g. `make encode_jpeg FILE=image.jpg`. The firmware decoder does not support progressive JPEGs.
encode_jpeg:
	@test -n "$(FILE)" || { echo "Usage: make encode_jpeg FILE=image.jpg"; exit 1; }
	@{ echo "-----BEGIN JPEG-----"; base64 < "$(FILE)" | fold -w 128; echo "-----END JPEG-----"; } \
		| if command -v pbcopy >/dev/null; then pbcopy && echo "Copied $(FILE) to the clipboard"; \
		elif command -v xclip >/dev/null; then xclip -selection clipboard && echo "Copied $(FILE) to the clipboard"; \
		else cat; fi
