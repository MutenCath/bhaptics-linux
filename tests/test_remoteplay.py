"""Remote Play toggle: the persisted LAN-bind setting and the host forwarder."""
import asyncio
import json
from unittest import mock

import player_daemon as pd
from tests.base import FakeVest, IsolatedTestCase


class RemotePlayTest(IsolatedTestCase):
    def test_default_is_loopback(self):
        self.assertFalse(pd.remote_play_enabled())

    def test_enable_persists_lan_bind(self):
        pd.set_remote_play(True)
        self.assertTrue(pd.remote_play_enabled())
        self.assertEqual(json.loads(pd.NETWORK_FILE.read_text())["bind"], "0.0.0.0")

    def test_set_remote_play_preserves_other_keys(self):
        pd.NETWORK_FILE.write_text('{"remote": "10.0.0.7"}')
        pd.set_remote_play(True)
        cfg = json.loads(pd.NETWORK_FILE.read_text())
        self.assertEqual(cfg["bind"], "0.0.0.0")
        self.assertEqual(cfg["remote"], "10.0.0.7")

    def test_disable_returns_to_loopback(self):
        pd.set_remote_play(True)
        pd.set_remote_play(False)
        self.assertFalse(pd.remote_play_enabled())

    def test_env_overrides_file(self):
        pd.set_remote_play(True)
        with mock.patch.dict("os.environ", {"BHAPTICS_BIND": "10.0.0.9"}):
            self.assertTrue(pd.remote_play_enabled())

    def test_malformed_file_falls_back_to_loopback(self):
        pd.NETWORK_FILE.write_text("not json")
        self.assertFalse(pd.remote_play_enabled())

    def test_non_dict_file_is_tolerated(self):
        pd.NETWORK_FILE.write_text('["nope"]')
        self.assertFalse(pd.remote_play_enabled())
        self.assertEqual(pd.remote_host_from_config(), "")


class RelayHostTest(IsolatedTestCase):
    def test_default_inactive(self):
        st = pd.PlayerState(FakeVest())
        self.assertFalse(st.relay_host)
        self.assertEqual(st.host_remote, "")
        self.assertEqual(st.relay_error, "")
        self.assertEqual(st.proxied, set())

    def test_persist_roundtrip(self):
        self.assertFalse(pd.relay_host_from_config())
        pd.set_relay_host(True)
        self.assertTrue(pd.relay_host_from_config())
        pd.set_relay_host(False)
        self.assertFalse(pd.relay_host_from_config())

    def test_stop_clears_state_and_persists_off(self):
        pd.set_relay_host(True)
        st = pd.PlayerState(FakeVest())
        st.relay_host = True
        st.host_remote = "10.0.0.5"
        st.relay_error = "boom"
        st.stop_relay_host()
        self.assertFalse(st.relay_host)
        self.assertEqual(st.host_remote, "")
        self.assertEqual(st.relay_error, "")
        self.assertFalse(pd.relay_host_from_config())

    def test_shutdown_stop_keeps_host_mode_configured(self):
        pd.set_relay_host(True)
        st = pd.PlayerState(FakeVest())
        st.relay_host = True
        st.stop_relay_host(persist=False)      # what daemon shutdown does
        self.assertFalse(st.relay_host)
        self.assertTrue(pd.relay_host_from_config())   # restored next start

    def test_status_exposes_relay_keys(self):
        st = pd.PlayerState(FakeVest())
        msg = json.loads(st.status_message())
        self.assertIn("RelayHost", msg)
        self.assertIn("RelayHostRemote", msg)
        self.assertIn("RelayHostError", msg)
        self.assertIn("RelayHostDevices", msg)
        self.assertIn("RelayHostBattery", msg)
        self.assertIn("RelayHostGames", msg)

    def test_status_ships_a_count_not_the_full_sdk2_list(self):
        st = pd.PlayerState(FakeVest())
        st.sdk2_events = {"death": {}, "hit": {}}
        msg = json.loads(st.status_message())
        self.assertEqual(msg["Sdk2EventCount"], 2)
        self.assertNotIn("Sdk2Events", msg)
        msg = json.loads(st.status_message(include_events=True))
        self.assertEqual(msg["Sdk2Events"], ["death", "hit"])

    def test_relay_session_status_and_silent_flag(self):
        st = pd.PlayerState(FakeVest())
        sess = pd.RelaySession("wss", "/v3/feedback/?workspace_id=x&api_key=secret",
                               "Dungeons of Eternity")
        self.assertNotIn("secret", sess.path)
        sess.started -= pd.SILENT_CLIENT_SECS + 1
        sess.msgs = 1
        st.relay_sessions[object()] = sess
        msg = json.loads(st.status_message())
        game = msg["RelayHostGames"][0]
        self.assertEqual(game["Label"], "Dungeons of Eternity")
        self.assertEqual(game["Messages"], 1)
        self.assertTrue(game["Silent"])
        self.assertNotIn("secret", json.dumps(msg))

    def test_silent_proxy_warns_once(self):
        st = pd.PlayerState(FakeVest())
        sess = pd.RelaySession("wss", "/v3/feedback", "Dungeons of Eternity")
        stats = {"msgs": 1, "plays": 0, "types": {"SdkPing": 1}}
        with mock.patch.object(pd.log, "warning") as warning:
            st._log_proxy_summary("wss", 60, stats, sess)
            self.assertEqual(warning.call_count, 1)
            sess.warned = True
            st._log_proxy_summary("wss", 60, stats, sess)
            self.assertEqual(warning.call_count, 1)

    def test_note_game_haptics_persists_once(self):
        st = pd.PlayerState(FakeVest())
        st.note_game_haptics("Dungeons of Eternity", appid="3189340", source="sdk2")
        activity = pd.load_game_activity()
        rec = activity[pd._norm_game("Dungeons of Eternity")]
        self.assertEqual(rec["name"], "Dungeons of Eternity")
        self.assertEqual(rec["appid"], "3189340")
        self.assertEqual(rec["haptics"], 1)
        self.assertIn("last_haptics", rec)

    def test_sdk2_workspace_label_reads_the_auth_cache(self):
        pd.SDK2_CACHE.mkdir(parents=True, exist_ok=True)
        (pd.SDK2_CACHE / "auth-h5bHd3YFnerGYLPx2rGv.json").write_text(json.dumps({
            "message": {"name": "Dungeons of Eternity"}}))
        self.assertEqual(pd.sdk2_workspace_label("h5bHd3YFnerGYLPx2rGv"),
                         "Dungeons of Eternity")
        self.assertEqual(pd.sdk2_workspace_label("nope"), "SDK2: nope")

    def test_sdk2_workspace_label_is_cached_for_the_hot_path(self):
        pd.SDK2_CACHE.mkdir(parents=True, exist_ok=True)
        path = pd.SDK2_CACHE / "auth-h5bHd3YFnerGYLPx2rGv.json"
        path.write_text(json.dumps({"message": {"name": "Dungeons of Eternity"}}))
        self.assertEqual(pd.sdk2_workspace_label("h5bHd3YFnerGYLPx2rGv"),
                         "Dungeons of Eternity")
        path.unlink()
        self.assertEqual(pd.sdk2_workspace_label("h5bHd3YFnerGYLPx2rGv"),
                         "Dungeons of Eternity")

    def test_host_mode_releases_the_local_vest_link(self):
        vest = FakeVest()
        st = pd.PlayerState(vest)

        async def go():
            await st.start_relay_host()     # needs a loop: it starts the finder
            self.assertTrue(vest.host_mode)
            st.stop_relay_host()
            self.assertFalse(vest.host_mode)
        asyncio.run(go())

    def test_start_releases_a_held_vest_link_immediately(self):
        # the vest allows one BLE connection: the remote device can only take
        # it once we let go, so start must not wait for the maintain loop
        vest = FakeVest()
        vest.connected = True
        st = pd.PlayerState(vest)

        async def go():
            await st.start_relay_host()
            st.stop_relay_host()
        asyncio.run(go())
        self.assertEqual(vest.closed, 1)
        self.assertFalse(vest.connected)

    def test_rapid_toggle_restarts_the_finder(self):
        # a cancelled task is not done() yet when the toggle flips back on;
        # start must not mistake the dying finder for a live one
        st = pd.PlayerState(FakeVest())

        async def go():
            await st.start_relay_host()
            first = st._finder
            st.stop_relay_host()
            await st.start_relay_host()
            self.assertIsNotNone(st._finder)
            self.assertIsNot(st._finder, first)
            st.stop_relay_host()
            self.assertIsNone(st._finder)
        asyncio.run(go())

    def test_proxy_failed_closes_remaining_proxies(self):
        # the remote device is gone: other games must not hang on dead pipes
        st = pd.PlayerState(FakeVest())
        st.relay_host = True
        st.host_remote = "10.0.0.5"

        class WS:
            def __init__(self):
                self.closed = False

            async def close(self):
                self.closed = True

        ws = WS()
        st.proxied.add(ws)

        async def go():
            st._proxy_failed(Exception("gone"))
            self.assertEqual(st.host_remote, "")
            self.assertTrue(st._config_failed)
            await asyncio.sleep(0.05)
            st.stop_relay_host()
        asyncio.run(go())
        self.assertTrue(ws.closed)

    def test_remote_device_state_from_sdk1_status(self):
        st = pd.PlayerState(FakeVest())
        st._note_remote_status(json.dumps(
            {"ConnectedDeviceCount": 1, "ConnectedPositions": ["Vest"], "Battery": 88}))
        self.assertEqual(st.host_remote_devices, ["Vest"])
        self.assertEqual(st.host_remote_battery, 88)
        st._note_remote_status(json.dumps(
            {"ConnectedDeviceCount": 0, "ConnectedPositions": []}))
        self.assertEqual(st.host_remote_devices, [])
        self.assertIsNone(st.host_remote_battery)

    def test_remote_device_state_from_sdk2_serverdevices(self):
        st = pd.PlayerState(FakeVest())
        st._note_remote_status(json.dumps({
            "Type": "ServerDevices",
            "Message": json.dumps([{"position": 0, "deviceName": "TactSuitPro",
                                    "connected": True, "battery": 55}])}))
        self.assertEqual(st.host_remote_devices, ["Vest"])
        self.assertEqual(st.host_remote_battery, 55)
        st._note_remote_status(json.dumps({
            "Type": "ServerDevices",
            "Message": json.dumps([{"position": 0, "connected": False}])}))
        self.assertEqual(st.host_remote_devices, [])

    def test_counts_plays_in_proxied_traffic(self):
        st = pd.PlayerState(FakeVest())
        stats = {"msgs": 0, "plays": 0, "types": {}}
        for payload in ({"Type": "SdkRequestAuth", "Message": "{}"},
                        {"Type": "SdkPlayDotMode", "Message": "{}"},
                        {"Type": "SdkPlay", "Message": "{}"},
                        {"Submit": [{"Type": "frame", "Key": "k"}]}):
            st._count_game_message(json.dumps(payload), stats)
        st._count_game_message(b"\x00binary frame", stats)
        self.assertEqual(stats["msgs"], 5)
        self.assertEqual(stats["plays"], 3)      # two SdkPlay* plus an SDK1 frame
        self.assertEqual(stats["types"]["SdkRequestAuth"], 1)
        self.assertEqual(stats["types"]["frame"], 1)

    def test_proxy_summary_names_the_message_types(self):
        line = pd.PlayerState._proxy_summary(
            "wss", 74.4, {"msgs": 132, "plays": 0,
                          "types": {"SdkPing": 12, "SdkRequestAuth": 1}})
        self.assertIn("WSS proxy closed after 74s", line)
        self.assertIn("132 messages, 0 haptics", line)
        self.assertIn("SdkPing x12", line)

    def test_proxy_summary_survives_no_stats(self):
        self.assertIn("0 messages, 0 haptics",
                      pd.PlayerState._proxy_summary("ws", 3.0, None))

    def test_remote_status_ignores_unrelated_or_binary_messages(self):
        st = pd.PlayerState(FakeVest())
        st._note_remote_status("not json")
        st._note_remote_status(b"\x00\x01\x02")          # binary frame
        st._note_remote_status(json.dumps({"Type": "ServerReady", "Message": ""}))
        st._note_remote_status(json.dumps({"big": "x" * 100}))  # no status keys
        self.assertEqual(st.host_remote_devices, [])
        self.assertIsNone(st.host_remote_battery)

    def test_remote_host_from_config(self):
        pd.NETWORK_FILE.write_text('{"remote": "10.0.0.7"}')
        self.assertEqual(pd.remote_host_from_config(), "10.0.0.7")

    def test_remote_host_missing(self):
        self.assertEqual(pd.remote_host_from_config(), "")

    def test_is_local_ip(self):
        self.assertTrue(pd._is_local_ip("127.0.0.1"))
        self.assertTrue(pd._is_local_ip("localhost"))
        self.assertFalse(pd._is_local_ip("203.0.113.9"))


class ReportVestTest(IsolatedTestCase):
    """Opt-in: tell *game* clients a vest is connected when we have none.

    Some native titles gate every effect on their device list; with the vest
    behind Remote Play that list would otherwise be empty. Our own UI must
    keep seeing the truth.
    """

    class FakeWS:
        def __init__(self):
            self.sent = []

        async def send(self, msg):
            self.sent.append(json.loads(msg))

    def devices(self, st):
        ws = self.FakeWS()
        asyncio.run(st.handle_sdk2(
            ws, {"Type": "SdkRequestAuthInit", "Message": "{}"}, "", ""))
        msg = next(m for m in ws.sent if m["Type"] == "ServerDevices")
        return json.loads(msg["Message"])[0]

    def test_truthful_by_default(self):
        st = pd.PlayerState(FakeVest())
        self.assertFalse(self.devices(st)["connected"])
        self.assertEqual(json.loads(st.status_message())["ConnectedDeviceCount"], 0)

    def test_opt_in_reports_a_vest_to_games_only(self):
        st = pd.PlayerState(FakeVest())
        asyncio.run(st.handle({"ReportVest": True}))
        self.assertTrue(self.devices(st)["connected"])
        self.assertEqual(json.loads(st.status_message())["ConnectedDeviceCount"], 0)
        self.assertEqual(
            json.loads(st.status_message(for_game=True))["ConnectedDeviceCount"], 1)

    def test_setting_persists(self):
        st = pd.PlayerState(FakeVest())
        asyncio.run(st.handle({"ReportVest": True}))
        self.assertTrue(pd.report_vest_always())
        self.assertTrue(pd.PlayerState(FakeVest()).report_vest)

    def test_device_record_carries_the_real_address_and_battery(self):
        class Vest:
            connected = True
            idle = False
            battery = 42
            address = "E1:10:52:47:A4:12"

            def mark_active(self):
                pass

        dev = self.devices(pd.PlayerState(Vest()))
        self.assertEqual(dev["address"], "E1:10:52:47:A4:12")
        self.assertEqual(dev["battery"], 42)
