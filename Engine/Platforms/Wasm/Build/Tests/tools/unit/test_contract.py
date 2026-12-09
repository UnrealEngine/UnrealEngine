from uewasm.lib import contract


def test_mime_types_come_from_the_contract() -> None:
    assert contract.mime_type("Game.wasm") == "application/wasm"
    assert contract.mime_type("a/B.JS") == "text/javascript"
    assert contract.mime_type("data.bin") == "application/octet-stream"


def test_debug_files_are_never_public() -> None:
    assert contract.never_public_reason("Game/Binaries/Wasm/Game.js.symbols") is not None
    assert contract.never_public_reason("Manifest_NonUFSFiles_Wasm.txt") is not None
    assert contract.never_public_reason("Game/Saved/Logs/Game.log") is not None


def test_game_files_are_public() -> None:
    assert contract.never_public_reason("Game/Binaries/Wasm/Game.js") is None
    assert contract.never_public_reason("Game/Content/Paks/global.ucas") is None
    assert contract.never_public_reason("SavedGames/readme.txt") is None


def test_every_setting_has_a_default() -> None:
    settings = contract.load().raw["page"]["settings"]
    for name, setting in settings.items():
        assert "default" in setting, name
        values = setting.get("values")
        if values is not None:
            assert setting["default"] in values, name
