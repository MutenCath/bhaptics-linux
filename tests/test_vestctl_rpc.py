"""vestctl's rpc() against a fake daemon: timeouts, missing keys, happy path."""
import asyncio
import json
import unittest

import tests.base  # noqa: F401  (sys.path setup for the repo root)
import vestctl
import websockets


class RpcTest(unittest.TestCase):
    def setUp(self):
        self._uri = vestctl.URI
        self.addCleanup(setattr, vestctl, "URI", self._uri)

    def _run(self, handler, call):
        async def flow():
            server = await websockets.serve(handler, "127.0.0.1", 0)
            port = server.sockets[0].getsockname()[1]
            vestctl.URI = f"ws://127.0.0.1:{port}/v2/feedbacks"
            try:
                await call()
            finally:
                server.close()
        asyncio.run(flow())

    def test_silent_daemon_times_out_instead_of_hanging(self):
        async def silent(ws):
            await asyncio.sleep(30)

        async def call():
            with self.assertRaises(asyncio.TimeoutError):
                await vestctl.rpc([])
        self._run(silent, call)

    def test_missing_wanted_key_raises_connection_error(self):
        async def no_wanted_key(ws):
            await ws.send(json.dumps({"Status": True}))
            async for _raw in ws:
                await ws.send(json.dumps({"Other": True}))

        async def call():
            with self.assertRaises(ConnectionError):
                await vestctl.rpc([{"ListAudioSources": True}], want="AudioSources")
        self._run(no_wanted_key, call)

    def test_happy_path_returns_reply_and_status(self):
        async def echo(ws):
            await ws.send(json.dumps({"Status": True, "ConnectedDeviceCount": 1}))
            async for raw in ws:
                json.loads(raw)
                await ws.send(json.dumps({"AudioSources": []}))

        async def call():
            reply, status = await vestctl.rpc([{"ListAudioSources": True}],
                                              want="AudioSources")
            self.assertEqual(reply["AudioSources"], [])
            self.assertEqual(status["ConnectedDeviceCount"], 1)
        self._run(echo, call)


class StatusFormatTest(unittest.TestCase):
    def test_local_vest(self):
        lines = vestctl.format_status({
            "ConnectedDeviceCount": 1, "Battery": 88,
            "AudioSource": "auto", "ActivePreset": "",
        })
        self.assertIn("vest: connected battery 88%", lines[0])
        self.assertIn("audio: off  source: games-only (auto)  preset: -", lines[2])

    def test_host_mode_shows_the_remote_vest_and_battery(self):
        lines = vestctl.format_status({
            "RelayHost": True, "RelayHostRemote": "192.168.1.130",
            "RelayHostDevices": ["Vest"], "RelayHostBattery": 67,
            "ConnectedDeviceCount": 0,
        })
        self.assertIn("vest: remote Vest battery 67% (relay 192.168.1.130)", lines[0])
        self.assertNotIn("NOT FOUND", lines[0])

    def test_host_mode_without_a_remote_vest_shows_the_error(self):
        lines = vestctl.format_status({
            "RelayHost": True, "RelayHostRemote": "10.0.0.5",
            "RelayHostDevices": [], "RelayHostError": "no vest device found",
        })
        self.assertIn("no vest connected", lines[0])
        self.assertIn("no vest device found", lines[0])

    def test_relay_game_is_listed_and_silent_sessions_get_a_hint(self):
        lines = vestctl.format_status({
            "RelayHost": True, "RelayHostRemote": "192.168.1.130",
            "RelayHostDevices": ["Vest"], "RelayHostBattery": 67,
            "RelayHostGames": [{
                "Label": "Dungeons of Eternity", "Seconds": 83,
                "Messages": 1, "Haptics": 0, "Active": True,
            }],
        })
        self.assertIn("Dungeons of Eternity (relay: 1 msg, 0 haptics, 83s "
                      "— silent; run vestctl doctor)", lines[1])

    def test_sdk2_event_count_is_reported_without_the_full_list(self):
        lines = vestctl.format_status({
            "Patterns": ["a", "b"], "Sdk2EventCount": 1075,
        })
        self.assertIn("patterns: 2  sdk2 events: 1075", lines[-1])


if __name__ == "__main__":
    unittest.main()
