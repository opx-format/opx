"""Exercise the native profile reader against the independent Python writer."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import docsys_project as profile


def fixture(root):
    assets = root / "assets"
    token = "b" * 32
    model = assets / "revit" / token
    model.mkdir(parents=True)
    (assets / "docsys-project.json").write_text(json.dumps(dict(
        profile=profile.PROFILE, sources=[], revitModel=dict(token=token))))
    mesh = dict(offset=0, positionsCount=9, normalCount=0, uvCount=0, indexCount=3,
                owners=[[0, "door"]])
    (model / "model.json").write_text(json.dumps(dict(version=2, geometryFile="geometry.bin",
        geometryBytes=48, materials=[], meshes=[mesh], elementsFile="elements.json")))
    (model / "geometry.bin").write_bytes(struct.pack("<9f3I", -1,0,-1, 1,0,-1, 0,0,1, 0,1,2))
    door = dict(category="Doors", name="Sample door", elementId="42", uniqueId="fixture",
                parameters=[dict(name="Width", raw=0, display="0.90 m")])
    (model / "elements.json").write_text(json.dumps(dict(version=1, elements={"door":door}, types={})))
    path = root / "fixture.opx"
    profile.pack(assets, dict(version=1, revitModel=dict(token=token, origin=[0,0,0]),
                              camera=dict(position=[0,-3,0], target=[0,0,0])), path)
    with path.open("r+b") as output:
        output.seek(profile.START + profile.CAPACITY)
        output.write(profile.SLOT.pack(b"DSSTATE1", 2, 1, bytes(32)))
    return path


def native(executable):
    with tempfile.TemporaryDirectory() as temp:
        path = fixture(Path(temp))
        command = [executable, "--docsys", str(path), "--state"]
        result = subprocess.run(command, check=True, capture_output=True, text=True)
        assert "generation: 1" in result.stdout
        assert json.loads(result.stdout.splitlines()[-1])["version"] == 1
        component = subprocess.run([executable, "--docsys", str(path), "--component", "door"],
                                   check=True, capture_output=True, text=True)
        assert json.loads(component.stdout.splitlines()[-1])["instance"]["elementId"] == "42"
        data = bytearray(path.read_bytes())
        for offset in (profile.START + 24, 152 + 32, profile.ARCHIVE + 14, len(data) - 6):
            data[offset] ^= 1
            path.write_bytes(data)
            result = subprocess.run(command, capture_output=True)
            assert result.returncode == 1, (offset, result)
            data[offset] ^= 1


if __name__ == "__main__":
    if sys.argv[1] == "--fixture":
        fixture(Path(sys.argv[2]))
    else:
        native(sys.argv[1])
