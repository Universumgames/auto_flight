"""Connects to the base station, records every packet and bridges socket clients to the device."""

from __future__ import annotations

import asyncio
import json
from datetime import datetime, timezone
from typing import Any

from bleak import BleakClient, BleakScanner
from bleak.backends.characteristic import BleakGATTCharacteristic
from bleak.backends.device import BLEDevice
from bleak.backends.scanner import AdvertisementData
from bleak.exc import BleakBluetoothNotAvailableError, BleakBluetoothNotAvailableReason, BleakError

from . import cbor
from .jsonfile import JSONArrayFile
from .protocol import (
    FRAGMENT_HEADER_SIZE,
    REFRESH_ALL_TYPES,
    REFRESH_UUID,
    SERVICE_UUID,
    STREAM_UUID,
    TYPE_NAMES,
    TYPE_VALUES,
    FragmentReassemblyBuffer,
    full_uuid,
    log,
    short_uuid,
    split_into_frames,
)
from .server import Client, SocketServer

SCAN_TIMEOUT = 10.0
RETRY_DELAY = 2.0
GATT_TIMEOUT = 10.0

_DENIED = {
    BleakBluetoothNotAvailableReason.DENIED_BY_USER,
    BleakBluetoothNotAvailableReason.DENIED_BY_SYSTEM,
    BleakBluetoothNotAvailableReason.DENIED_BY_UNKNOWN,
}


def _compact(value: Any) -> str:
    return json.dumps(value, separators=(",", ":"), ensure_ascii=False, allow_nan=False)


class FlightBridge:
    def __init__(
        self,
        output: JSONArrayFile | None,
        server: SocketServer | None,
        name_filter: str | None,
        include_raw: bool,
    ):
        self.output = output
        self.server = server
        self.name_filter = name_filter
        self.include_raw = include_raw
        self._address: str | None = None  # remembered after the first connection
        self._client: BleakClient | None = None
        self._characteristics: dict[str, BleakGATTCharacteristic] = {}
        # The base station notifies one packet at a time, so one buffer serves the stream.
        self._buffer = FragmentReassemblyBuffer()
        # One GATT write at a time: every packet shares the stream characteristic, and the base
        # station reassembles per characteristic, so fragments of two writes must not interleave.
        self._gatt_lock = asyncio.Lock()
        if server:
            server.on_line = self.handle_client_line

    # MARK: - Connection loop

    async def run(self) -> None:
        """Scans, connects, records until disconnected, then starts over; runs until cancelled."""
        while True:
            device = await self._find_device()
            if device is None:
                continue
            disconnected = asyncio.Event()
            loop = asyncio.get_running_loop()
            client = BleakClient(
                device,
                disconnected_callback=lambda _: loop.call_soon_threadsafe(disconnected.set),
                services=[full_uuid(SERVICE_UUID)],
            )
            try:
                await client.connect()
                self._address = device.address
                self._client = client
                await self._setup(client)
                await disconnected.wait()
                log.warning("Disconnected - reconnecting")
            except BleakBluetoothNotAvailableError:
                raise
            except (BleakError, OSError, asyncio.TimeoutError) as e:
                log.warning("Connection failed: %s - retrying", e or type(e).__name__)
                await asyncio.sleep(RETRY_DELAY)
            finally:
                self._client = None
                self._characteristics.clear()
                self._buffer = FragmentReassemblyBuffer()
                if client.is_connected:
                    await client.disconnect()

    async def _find_device(self) -> BLEDevice | None:
        target = f"device {self._address}" if self._address else f"devices advertising service {SERVICE_UUID}"
        if self.name_filter and not self._address:
            target += f' with name containing "{self.name_filter}"'
        log.info("Scanning for %s…", target)

        def matches(device: BLEDevice, adv: AdvertisementData) -> bool:
            if self._address:
                return device.address == self._address
            if self.name_filter:
                name = adv.local_name or device.name or ""
                return self.name_filter.lower() in name.lower()
            return True

        try:
            device = await BleakScanner.find_device_by_filter(
                matches, timeout=SCAN_TIMEOUT, service_uuids=[full_uuid(SERVICE_UUID)]
            )
        except BleakBluetoothNotAvailableError as e:
            if e.reason in _DENIED:
                log.error("Bluetooth permission denied - on macOS allow your terminal under "
                          "System Settings > Privacy & Security > Bluetooth.")
                raise
            if e.reason in (BleakBluetoothNotAvailableReason.NO_BLUETOOTH,
                            BleakBluetoothNotAvailableReason.NO_BLE_CENTRAL_ROLE):
                log.error("No usable Bluetooth LE adapter found.")
                raise
            log.warning("Bluetooth not available (%s) - waiting", e.reason.name)
            await asyncio.sleep(RETRY_DELAY)
            return None
        except (BleakError, OSError) as e:
            log.warning("Scan failed: %s - retrying", e)
            await asyncio.sleep(RETRY_DELAY)
            return None
        if device:
            log.info('Found "%s" (%s) - connecting', device.name or "Unknown Device", device.address)
        return device

    async def _setup(self, client: BleakClient) -> None:
        service = client.services.get_service(full_uuid(SERVICE_UUID))
        if service is None:
            raise BleakError(f"service {SERVICE_UUID} not found on device")
        for char in service.characteristics:
            self._characteristics[short_uuid(char.uuid)] = char
        stream = self._characteristics.get(STREAM_UUID)
        if stream is None or REFRESH_UUID not in self._characteristics:
            raise BleakError(f"characteristics {STREAM_UUID}/{REFRESH_UUID} not found - "
                             "base station firmware is likely older than this tool")
        await client.start_notify(stream, self._on_notify)
        # Ask for every cached packet; they arrive as regular notifications on the stream.
        await self.request_refresh(REFRESH_ALL_TYPES)
        log.info("Subscribed to the packet stream, recording (Ctrl-C to stop)")

    async def request_refresh(self, packet_type: int) -> None:
        """Asks the base station to re-send its cached packets of `packet_type` (one per
        source), or all of them for REFRESH_ALL_TYPES. Works for any type byte."""
        char = self._connected_characteristic(REFRESH_UUID)
        async with self._gatt_lock:
            await asyncio.wait_for(
                self._client.write_gatt_char(char, bytes([packet_type]), response=True), GATT_TIMEOUT
            )

    # MARK: - Receiving

    def _on_notify(self, char: BleakGATTCharacteristic, data: bytearray) -> None:
        complete = self._buffer.ingest(bytes(data))
        if complete is not None:
            self._record(complete)

    def _record(self, payload: bytes) -> None:
        entry: dict[str, Any] = {
            "receivedAt": datetime.now(timezone.utc).isoformat(timespec="milliseconds").replace("+00:00", "Z"),
        }
        try:
            packet = cbor.decode(payload)
            packet_type = packet.get("type") if isinstance(packet, dict) else None
            topic = TYPE_NAMES.get(packet_type, "unknown")
            entry["type"] = packet_type
            entry["topic"] = topic
            entry["packet"] = packet
            if self.include_raw:
                entry["raw"] = payload.hex()
            source = packet.get("id", "?") if isinstance(packet, dict) else "?"
            log.info("%s from %s (%d bytes)", topic, source, len(payload))
        except cbor.CBORError as e:
            entry["topic"] = "unknown"
            entry["error"] = str(e)
            entry["raw"] = payload.hex()
            log.warning("failed to decode %d bytes: %s", len(payload), e)

        if self.server:
            self.server.broadcast(_compact(entry))
        if self.output:
            try:
                self.output.append(entry)
            except OSError as e:
                log.error("Failed to write to output file: %s", e)

    # MARK: - Writing

    def _connected_characteristic(self, uuid: str) -> BleakGATTCharacteristic:
        if self._client is None or not self._client.is_connected or not self._characteristics:
            raise BleakError("not connected")
        char = self._characteristics.get(uuid)
        if char is None:
            raise BleakError(f"characteristic {uuid} not found on device")
        return char

    async def write(self, payload: bytes) -> None:
        """Writes one packet to the stream in fragments that fit the ATT MTU, reassembled by the
        base station (BluetoothManager::handleFragmentedWrite), like the iOS app's write(data:)."""
        char = self._connected_characteristic(STREAM_UUID)
        frames = split_into_frames(payload, char.max_write_without_response_size - FRAGMENT_HEADER_SIZE)
        async with self._gatt_lock:
            for frame in frames:
                # The firmware only declares BLE_GATT_CHR_F_WRITE, so always write with response.
                await asyncio.wait_for(self._client.write_gatt_char(char, frame, response=True), GATT_TIMEOUT)

    # MARK: - Socket clients

    async def handle_client_line(self, line: str, client: Client) -> None:
        """`{"packet": {...}}` writes the packet as CBOR to the stream; `{"type": 17}` or
        `{"topic": "position"}` without `packet` asks for the cached packets of that type."""
        def reply(**fields: Any) -> None:
            if seq is not None:
                fields["seq"] = seq
            self.server.send(_compact(fields), client)

        seq = None
        try:
            message = json.loads(line)
        except ValueError as e:
            reply(error=f"invalid JSON: {e}")
            return
        if not isinstance(message, dict):
            reply(error="expected a JSON object")
            return
        seq = message.get("seq")

        if "characteristic" in message:
            reply(error='"characteristic" is no longer supported: every packet uses one stream, '
                        'send "packet" to write or "type"/"topic" to request cached packets')
            return

        try:
            if "packet" in message:
                packet = message["packet"]
                packet_type = packet.get("type") if isinstance(packet, dict) else None
                if not isinstance(packet_type, int):
                    reply(error='"packet" must be an object with an integer "type"')
                    return
                payload = cbor.encode(packet)
                log.info("Writing %s (%d bytes) from %s", TYPE_NAMES.get(packet_type, "unknown"), len(payload),
                         client.label)
                await self.write(payload)
            else:
                packet_type = message.get("type")
                if packet_type is None and message.get("topic") in TYPE_VALUES:
                    packet_type = TYPE_VALUES[message["topic"]]
                if not isinstance(packet_type, int) or not 0 <= packet_type <= 0xFF:
                    reply(error='missing "packet", or a "type" (0-255) / known "topic" to refresh')
                    return
                await self.request_refresh(packet_type)
        except asyncio.TimeoutError:
            reply(error="device did not respond in time")
            return
        except Exception as e:  # report anything else to the client instead of dropping it
            reply(error=str(e) or type(e).__name__)
            return
        reply(ack=packet_type)
