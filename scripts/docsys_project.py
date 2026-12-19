"""Read and write the optional DocSys project profile using Python 3.10+."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import struct
import tempfile
import uuid
import zipfile

PROFILE = "docsys.cloudview.project/1"
HEADER = struct.Struct("<4sHHIIQQQQQ16s64s")
DIRECTORY = struct.pack("<4sHHII", b"OPXD", 1, 0, 3, 0)
DESCRIPTOR = struct.Struct("<IHHQQQ16s")
SLOT = struct.Struct("<8sQQ32s")
CAPACITY = 4 << 20
START = HEADER.size + len(DIRECTORY) + 3 * DESCRIPTOR.size
ARCHIVE = START + 2 * CAPACITY
ROLES = [uuid.uuid5(uuid.NAMESPACE_URL, "https://docsys.de/opx/project/v1/" + role).bytes
         for role in ("state-a", "state-b", "assets")]


def require(condition, message):
    if not condition:
        raise ValueError(message)


def prefix(size, identity):
    require(size > ARCHIVE, "Empty project archive")
    header = HEADER.pack(b"OPX\0", 1, 0, 136, 0, size, 136, 0, 0, 0, identity, bytes(64))
    lengths = (CAPACITY, CAPACITY, size - ARCHIVE)
    return header + DIRECTORY + b"".join(
        DESCRIPTOR.pack(255, 1, 0, START + i * CAPACITY, length, 0, ROLES[i])
        for i, length in enumerate(lengths))


def read_state(stream):
    stream.seek(0)
    raw = stream.read(START)
    require(len(raw) == START, "Short project header")
    identity = HEADER.unpack_from(raw)[10]
    require(raw == prefix(stream.seek(0, 2), identity), "Invalid project layout or role IDs")
    valid = []
    for offset in (START, START + CAPACITY):
        stream.seek(offset)
        magic, generation, length, digest = SLOT.unpack(stream.read(SLOT.size))
        if magic != b"DSSTATE1" or not 0 < length <= CAPACITY - SLOT.size:
            continue
        body = stream.read(length)
        if hashlib.sha256(struct.pack("<QQ", generation, length) + body).digest() != digest:
            continue
        try:
            data = json.loads(body)
        except ValueError:
            continue
        if isinstance(data, dict) and data.get("profile") == PROFILE and isinstance(data.get("state"), dict):
            valid.append((generation, data["state"]))
    require(valid, "No intact project state")
    generation, state = max(valid, key=lambda item: item[0])
    return identity.hex(), generation, state


def check_name(name):
    require(name == "docsys-project.json" or name.startswith(("cache/", "sources/", "revit/", "surface/")),
            "Unknown project namespace")
    require(not any(c in name for c in ("\\", ":", "\0")) and
            all(part not in ("", ".", "..") for part in name.split("/")), "Unsafe asset name")


def metadata(archive, name, limit=64 << 20):
    require(archive.getinfo(name).file_size <= limit, "Metadata exceeds reader limit")
    data = json.loads(archive.read(name))
    require(isinstance(data, dict), "Expected JSON object in " + name)
    return data


def check_model(archive, model, verify):
    base = "revit/" + model["token"] + "/"
    data = metadata(archive, base + "model.json", 512 << 20)
    require(data["version"] in (1, 2), "Unknown model version")
    for material in data.get("materials", []):
        texture = material.get("texture")
        if texture:
            require(re.fullmatch(r"texture-[0-9a-f]+\.(png|jpe?g)", texture), "Invalid texture")
            archive.getinfo(base + texture)
    if "elementsFile" in data:
        require(data["elementsFile"] == "elements.json", "Invalid element resource")
        table = metadata(archive, base + "elements.json", 256 << 20)
        require(table["version"] == 1, "Unknown element table")
        for record in table["elements"].values():
            if record.get("typeKey") is not None:
                require(record["typeKey"] in table["types"], "Missing Revit type")
        for mesh in data["meshes"]:
            count = mesh["indexCount"] if data["version"] == 2 else len(mesh["indices"])
            previous = -1
            for first, owner in mesh.get("owners", []):
                require(type(first) is int and previous < first < count // 3 and
                        (previous >= 0 or first == 0), "Invalid triangle range")
                require(owner == "" or owner in table["elements"], "Unknown triangle owner")
                previous = first
    if data["version"] == 2:
        offset = 0
        for mesh in data["meshes"]:
            counts = [mesh[k] for k in ("positionsCount", "normalCount", "uvCount", "indexCount")]
            require(all(type(n) is int and n >= 0 for n in counts), "Invalid geometry counts")
            xyz, normals, uv, indices = counts
            require(mesh["offset"] == offset and xyz >= 9 and xyz % 3 == 0 and
                    normals in (0, xyz) and uv in (0, xyz // 3 * 2) and
                    indices >= 3 and indices % 3 == 0, "Invalid mesh layout")
            offset += sum(counts) * 4
        require(data["geometryFile"] == "geometry.bin" and
                offset == data["geometryBytes"] == archive.getinfo(base + "geometry.bin").file_size
                and offset <= 1 << 30, "Invalid geometry extent")
    if model.get("ifc") is not None:
        require("elementsFile" in data, "IFC requires an element table")
        for field, stem, suffix in (("sha256", "source-", ".ifc"), ("index", "ifc-", ".json")):
            digest = model["ifc"][field]
            require(re.fullmatch("[a-f0-9]{64}", digest), "Invalid IFC digest")
            name = base + stem + digest + suffix
            archive.getinfo(name)
            if field == "index":
                index = metadata(archive, name, 256 << 20)
                require(index["version"] == 1, "Unknown IFC index")
                guids = set()
                for key, obj in index["objects"].items():
                    guid = obj["globalId"]
                    require(key in table["elements"] and guid not in guids and
                            re.fullmatch("[0-3][a-zA-Z0-9_$]{21}", guid), "Ambiguous IFC link")
                    guids.add(guid)
                    for scope, group in obj["groups"]:
                        require(str(group) in index["definitions"], "Missing IFC property group")
                require(len(guids) == model["ifc"]["count"], "IFC object count mismatch")
            if verify:
                check = hashlib.sha256()
                with archive.open(name) as src:
                    while block := src.read(1 << 20):
                        check.update(block)
                require(check.hexdigest() == digest, "IFC digest mismatch")


def check_surface(archive, surface):
    for key, size in (("translation", 3), ("scale", 3), ("quaternion", 4)):
        values = surface[key]
        require(len(values) == size and all(type(x) in (int, float) and math.isfinite(x) for x in values),
                "Invalid Surface transform")
    require(type(surface["visible"]) is bool and all(surface["scale"]) and
            math.isclose(math.hypot(*surface["quaternion"]), 1, abs_tol=1e-5), "Invalid Surface pose")
    assets = metadata(archive, "surface/project.json")["assets"]
    selected = False
    for asset in assets:
        key = asset["id"]
        require("/" not in key and asset["kind"] == "mesh", "Invalid Surface asset")
        selected |= key == surface["asset"]
        base = "surface/assets/" + key + "/"
        if asset.get("meshLod"):
            archive.getinfo(base + asset["meshLod"])
            continue
        parts = asset.get("previewParts") or asset.get("parts")
        require(parts, "Missing mesh parts")
        for part in parts:
            stem = base + part["key"]
            archive.getinfo(stem + ".bin")
            archive.getinfo(stem + "-index.bin")
            if part.get("uv"):
                archive.getinfo(stem + "-uv.bin")
            if part.get("texture"):
                archive.getinfo(base + part["texture"])
            elif part.get("colors"):
                archive.getinfo(stem + "-colors.bin")
    require(selected, "Missing selected Surface mesh")


def inspect_project(path, verify=False):
    with open(path, "rb") as stream:
        identity, generation, state = read_state(stream)
        with zipfile.ZipFile(stream) as archive:
            entries = archive.infolist()
            require(0 < len(entries) <= 100000, "Invalid entry count")
            names = set()
            expected = ARCHIVE
            for entry in entries:
                check_name(entry.orig_filename)
                name = entry.filename.casefold()
                require(name not in names and entry.flag_bits & ~2048 == 0 and
                        entry.compress_type == 0 and entry.compress_size == entry.file_size and
                        entry.header_offset == expected, "Invalid stored entry")
                names.add(name)
                with archive.open(entry) as member:
                    expected = stream.tell() + entry.file_size
                    if verify:
                        while member.read(1 << 20):
                            pass
            require(expected == archive.start_dir, "Unexpected bytes before ZIP directory")
            manifest = metadata(archive, "docsys-project.json", 1 << 20)
            require(manifest["profile"] == PROFILE, "Wrong project profile")
            sources = []
            for source in manifest["sources"]:
                key = source["id"]
                require(re.fullmatch("[a-z0-9_-]+", key) and key not in sources, "Invalid source ID")
                sources.append(key)
                base = "cache/" + key + "/"
                cache = metadata(archive, base + "manifest.json")
                require(cache["cacheVersion"] == 3, "Unsupported point cache")
                for file in ("metadata.json", "hierarchy.bin", "octree.bin"):
                    archive.getinfo(base + "potree2/" + file)
                if source.get("edited") is True:
                    require(key.startswith("edit-") and cache.get("edited") is True and cache["images"] == [],
                            "Invalid edited source")
                else:
                    require(not cache.get("edited") and source["source"] == "sources/" + key + ".e57"
                            and archive.getinfo(source["source"]).file_size == source["size"], "Invalid E57")
            for key, check in (("revitModel", check_model), ("surfaceMesh", check_surface)):
                value = state.get(key)
                if value is not None or manifest.get(key) is not None:
                    require(isinstance(value, dict) and isinstance(manifest.get(key), dict) and
                            re.fullmatch("[a-f0-9]{32}", value["token"]) and
                            value["token"] == manifest[key]["token"], "Inconsistent " + key)
                    if key == "revitModel":
                        check(archive, value, verify)
                    else:
                        check(archive, value)
            require(sources or state.get("revitModel") or state.get("surfaceMesh"), "Empty project")
            return dict(identity=identity, generation=generation, sources=sources,
                        entries=len(entries), state=state)


def pack(folder, state, destination):
    """Write a new file from an explicit archive tree. Never replace a project."""
    require(isinstance(state, dict), "Expected project state")
    body = json.dumps(dict(profile=PROFILE, state=state), allow_nan=False,
                      separators=(",", ":"), ensure_ascii=False).encode()
    require(len(body) <= CAPACITY - SLOT.size, "State too large")
    digest = hashlib.sha256(struct.pack("<QQ", 1, len(body)) + body).digest()
    folder = Path(folder).resolve()
    destination = Path(destination).absolute()
    require(not destination.resolve().is_relative_to(folder), "Output inside asset directory")
    with tempfile.TemporaryDirectory(dir=destination.parent) as temp:
        assets = Path(temp) / "assets.zip"
        with zipfile.ZipFile(assets, "w", allowZip64=True) as archive:
            for file in sorted(folder.rglob("*")):
                require(not file.is_symlink() and file.resolve().is_relative_to(folder), "Linked asset")
                if file.is_dir():
                    continue
                name = file.relative_to(folder).as_posix()
                check_name(name)
                require(file.is_file(), "Expected regular asset")
                archive.write(file, name)
        candidate = Path(temp) / "project.opx"
        with candidate.open("xb") as out, assets.open("rb") as src:
            out.write(prefix(ARCHIVE + assets.stat().st_size, uuid.uuid4().bytes))
            out.write(SLOT.pack(b"DSSTATE1", 1, len(body), digest))
            out.write(body)
            out.seek(ARCHIVE)
            shutil.copyfileobj(src, out, 1 << 20)
        inspect_project(candidate, verify=True)
        os.link(candidate, destination)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("--verify", action="store_true", help="Stream all CRCs and IFC hashes")
    parser.add_argument("--pack", nargs=2, metavar=("ASSETS", "STATE_JSON"))
    args = parser.parse_args()
    try:
        if args.pack:
            folder, state_file = args.pack
            pack(folder, json.loads(Path(state_file).read_bytes()), args.project)
        report = inspect_project(args.project, args.verify)
        report["stateFields"] = sorted(report.pop("state"))
        print(json.dumps(report, indent=2))
    except (ValueError, KeyError, TypeError, OSError, zipfile.BadZipFile) as error:
        parser.error(str(error))
