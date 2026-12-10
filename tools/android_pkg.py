"""Package the Android bindings and the pinned subject segmentation libraries."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import xml.etree.ElementTree as ET
import zipfile

GOOGLE = "https://dl.google.com/dl/android/"
CENTRAL = "https://repo.maven.apache.org/maven2/"
ANDROID = "{http://schemas.android.com/apk/res/android}"
NAME = ANDROID + "name"
ET.register_namespace("android", ANDROID[1:-1])


def matches(path, digest):
    return path.is_file() and hashlib.sha256(path.read_bytes()).hexdigest() == digest


def fetch(path, digest, urls):
    if matches(path, digest):
        return path
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=path.parent) as temp:
        part = Path(temp) / path.name
        for url in urls:
            result = subprocess.run(
                ["curl", "--fail", "--silent", "--show-error", "--location",
                 "--retry", "2", "--max-time", "90", url, "-o", str(part)],
                stderr=subprocess.PIPE,
            )
            if result.returncode == 0:
                if not matches(part, digest):
                    raise ValueError("Unexpected SHA-256 for " + url)
                part.replace(path)
                return path
        raise RuntimeError(f"Could not download {path.name}: {result.stderr.decode().strip()}")


def platform(tools):
    # AAPT1 can read the API 31 table and the android:lStar attribute in AndroidX.
    digest = "d53c940da56e816deb259c3b43b667b43d82d8615029ee10fa5bff641ef0123d"
    target = tools / "android-31.jar"
    if matches(target, digest):
        return target
    name = "platform-31_r01.zip"
    sdk = fetch(tools / name, "1d69fe1d7f9788d82ff3a374faf4f6ccc9d1d372aa84a86b5bcfb517523b0b3f",
                [GOOGLE + "repository/" + name])
    with tempfile.TemporaryDirectory(dir=tools) as temp, zipfile.ZipFile(sdk) as archive:
        jar = Path(archive.extract("android-12/android.jar", temp))
        if not matches(jar, digest):
            raise ValueError("Unexpected SHA-256 for Android API 31")
        jar.replace(target)
    sdk.unlink()
    return target


def merge(root, lib):
    app = root.find("application")
    for node in lib.iter():
        for key, value in node.attrib.items():
            if "${applicationId}" in value:
                node.set(key, value.replace("${applicationId}", root.get("package")))
    for node in lib:
        if node.tag in ("permission", "uses-permission"):
            if not any(item.get(NAME) == node.get(NAME) for item in root.findall(node.tag)):
                root.insert(0, node)
    for node in lib.findall("application/*"):
        current = next((item for item in app.findall(node.tag) if item.get(NAME) == node.get(NAME)), None)
        if current is None:
            app.append(node)
        else:
            for item in node.findall("meta-data"):
                if not any(pref.get(NAME) == item.get(NAME) for pref in current.findall("meta-data")):
                    current.append(item)


def unpack(path, dest):
    with zipfile.ZipFile(path) as archive:
        for member in archive.namelist():
            rel = Path(member)
            if rel.is_absolute() or ".." in rel.parts:
                raise ValueError("Invalid archive path in " + path.name)
            if member in ("classes.jar", "AndroidManifest.xml") or member.startswith(("res/", "libs/")):
                archive.extract(member, dest)
    res = dest / "res"
    for file in res.glob("values*/*.xml"):
        if b"<id " not in file.read_bytes():
            continue
        doc = ET.parse(file)
        for node in doc.findall("id"):
            node.tag = "item"
            node.set("type", "id")
        doc.write(file, encoding="utf-8", xml_declaration=True)
    return res


def build(args):
    scratch = args.work
    jars, res, packages = [], [], set()
    doc = ET.parse(args.src / "AndroidManifest.xml")
    lock = Path(__file__).with_name("segment.json")
    cache = args.tools / "maven"
    shared = os.environ.get("M3_MAVEN")
    for lib in json.loads(lock.read_text())["libraries"]:
        rel, digest = lib["path"], lib["sha256"]
        path = Path(shared) / rel if shared else cache / rel
        if not matches(path, digest):
            urls = [GOOGLE + "maven2/" + rel, CENTRAL + rel]
            if not rel.startswith(("androidx/", "com/google/android/", "com/google/firebase/", "com/google/mlkit/")):
                urls.reverse()
            path = fetch(cache / rel, digest, urls)
        if path.suffix == ".jar":
            jars.append(path)
            continue
        dest = scratch / path.stem
        folder = unpack(path, dest)
        if folder.is_dir():
            res.append(folder)
        jars.extend([dest / "classes.jar", *sorted((dest / "libs").glob("*.jar"))])
        manifest = ET.parse(dest / "AndroidManifest.xml").getroot()
        packages.add(manifest.get("package"))
        merge(doc.getroot(), manifest)
    manifest = scratch / "AndroidManifest.xml"
    doc.write(manifest, encoding="utf-8", xml_declaration=True)
    generated, classes = (scratch / name for name in ("generated", "classes"))
    generated.mkdir()
    classes.mkdir()
    sdk = platform(args.tools)
    javac_sdk = Path(args.sdk) if args.sdk else sdk
    cmd = [args.aapt, "package", "-f", "--auto-add-overlay", "-m", "-J", generated,
           "--extra-packages", ":".join(sorted(packages)), "-M", manifest, "-I", sdk]
    for folder in [args.src / "res", *res]:
        if folder.is_dir():
            cmd.extend(["-S", folder])
    subprocess.run([*cmd, "-A", args.src / "assets", "-F", args.apk], check=True)
    sources = sorted(args.src.glob("java/**/*.java")) + sorted(generated.rglob("*.java"))
    path = os.pathsep.join(map(str, [javac_sdk, *jars]))
    subprocess.run(["javac", "--release", "8", "-encoding", "UTF-8", "-classpath", path, "-d", classes,
                    *sources], check=True)
    program = scratch / "program.jar"
    with zipfile.ZipFile(program, "w", zipfile.ZIP_DEFLATED) as out:
        for file in sorted(classes.rglob("*.class")):
            out.write(file, file.relative_to(classes))
    subprocess.run(["java", "-Xmx768m", "-cp", args.r8, "com.android.tools.r8.D8", "--thread-count", "2",
                    "--min-api", "21", "--lib", javac_sdk, "--output", scratch / "classes.zip", program, *jars],
                   check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("src", "tools", "work", "aapt", "r8", "apk"):
        parser.add_argument("--" + arg, type=Path, required=True)
    parser.add_argument("--sdk")
    build(parser.parse_args())
