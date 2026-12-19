import hashlib
import json
from pathlib import Path
import struct
import tempfile
import unittest

import docsys_project as profile


class ProjectTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.assets = self.root / "assets"
        self.path = self.root / "project.opx"
        self.token = "a" * 32
        self.model = self.assets / "revit" / self.token
        self.model.mkdir(parents=True)
        self.state = {"version": 1, "revitModel": {"token": self.token}, "reviewPoints": [{"id": "p"}]}
        self.manifest = {"profile": profile.PROFILE, "sources": [], "revitModel": {"token": self.token}}
        self.mesh = dict(offset=0, positionsCount=9, normalCount=0, uvCount=0, indexCount=3,
                         owners=[[0, "door"]])
        self.geometry = dict(version=2, geometryFile="geometry.bin", geometryBytes=48,
                             meshes=[self.mesh], elementsFile="elements.json")
        (self.model / "geometry.bin").write_bytes(struct.pack("<9f3I", 0,0,0, 1,0,0, 0,1,0, 0,1,2))
        (self.model / "elements.json").write_text(json.dumps(dict(version=1, elements={"door": {}}, types={})))

    def write(self):
        (self.assets / "docsys-project.json").write_text(json.dumps(self.manifest))
        (self.model / "model.json").write_text(json.dumps(self.geometry))
        profile.pack(self.assets, self.state, self.path)

    def test_roundtrip_and_torn_update(self):
        self.write()
        with self.path.open("r+b") as f:
            f.seek(profile.START + profile.CAPACITY)
            f.write(profile.SLOT.pack(b"DSSTATE1", 2, 1, bytes(32)))
        report = profile.inspect_project(self.path, True)
        self.assertEqual(report["generation"], 1)
        self.assertEqual(report["state"], self.state)
        with self.assertRaises(FileExistsError):
            self.write()

    def test_bad_geometry_or_owner(self):
        for key, value in (("offset", 4), ("owners", [[1, "door"]]), ("owners", [[0, "missing"]])):
            with self.subTest(key=key, value=value):
                original = self.mesh[key]
                self.mesh[key] = value
                with self.assertRaises(ValueError):
                    self.write()
                self.assertFalse(self.path.exists())
                self.mesh[key] = original

    def test_ifc_hash_binding(self):
        source = b"IFC test bytes"
        digest = hashlib.sha256(source).hexdigest()
        index = json.dumps(dict(version=1, objects={}, definitions={})).encode()
        index_id = hashlib.sha256(index).hexdigest()
        self.state["revitModel"]["ifc"] = dict(sha256=digest, index=index_id, count=0)
        (self.model / ("ifc-" + index_id + ".json")).write_bytes(index)
        target = self.model / ("source-" + digest + ".ifc")
        target.write_bytes(b"wrong")
        with self.assertRaisesRegex(ValueError, "digest mismatch"):
            self.write()
        target.write_bytes(source)
        self.write()

    def test_surface_and_edited_cloud(self):
        surface = self.assets / "surface"
        mesh = surface / "assets" / "test"
        mesh.mkdir(parents=True)
        asset = dict(id="test", kind="mesh", parts=[dict(key="piece")])
        (surface / "project.json").write_text(json.dumps(dict(assets=[asset])))
        for name in ("piece.bin", "piece-index.bin"):
            (mesh / name).write_bytes(b"test")
        self.manifest["surfaceMesh"] = dict(token=self.token)
        self.state["surfaceMesh"] = dict(token=self.token, asset="test", visible=True,
                                         translation=[0,0,0], quaternion=[0,0,0,1], scale=[1,1,1])
        self.manifest["sources"] = [dict(id="edit-test", edited=True)]
        cache = self.assets / "cache" / "edit-test"
        (cache / "potree2").mkdir(parents=True)
        (cache / "manifest.json").write_text(json.dumps(dict(cacheVersion=3, edited=True, images=[])))
        for name in ("metadata.json", "hierarchy.bin", "octree.bin"):
            (cache / "potree2" / name).write_bytes(b"test")
        self.write()
        self.assertEqual(profile.inspect_project(self.path)["sources"], ["edit-test"])


if __name__ == "__main__":
    unittest.main()
