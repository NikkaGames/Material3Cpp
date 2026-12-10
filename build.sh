#!/system/bin/sh
set -eu

native_only=false
if [ "${1:-}" = native ]; then
    native_only=true
    shift
fi

root_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ndk_dir=${M3_NDK:-/data/user/0/com.aide.clone/no_backup/ndksupport-1710240003/android-ndk-aide}
aapt_bin=${M3_AAPT:-/data/user/0/com.aide.clone/no_backup/.aide/aapt}
sdk_jar=${M3_ANDROID_JAR:-}
out_dir=${M3_OUT:-"$root_dir/../../.artifacts/sandbox"}
src_dir="$root_dir/app/src/main"
cpp_dir="$src_dir/cpp"
tools_dir="$out_dir/tools"
apk_dir="$out_dir/apk"
ndk_out="$out_dir/ndk"
dest_dir="$out_dir/outputs/apk/debug"
apk_file="$dest_dir/app-debug.apk"

python_bin=${M3_PYTHON:-python3}
command -v "$python_bin" >/dev/null || { echo "Missing build tool: $python_bin" >&2; exit 1; }
if [ "$native_only" = false ]; then
    for task_tool in java javac keytool curl sha256sum; do
        command -v "$task_tool" >/dev/null || { echo "Missing build tool: $task_tool" >&2; exit 1; }
    done
    test -x "$aapt_bin" || { echo "Set M3_AAPT to an executable aapt binary" >&2; exit 1; }
    test -z "$sdk_jar" || test -f "$sdk_jar" || { echo "Set M3_ANDROID_JAR to android.jar" >&2; exit 1; }
    for font_name in sans.ttf sans_bold.ttf sans_500.ttf icons.ttf symbols.ttf \
        text_italic.ttf text_bold_it.ttf text_mono.ttf story_roboto.ttf story_serif.ttf story_cond.ttf \
        story_merri.ttf emoji.pack emoji_2642.rgba; do
        test -f "$src_dir/assets/$font_name" || { echo "Missing app/src/main/assets/$font_name" >&2; exit 1; }
    done
fi

mkdir -p "$tools_dir" "$apk_dir" "$ndk_out" "$dest_dir"
if [ -x "$ndk_dir/build/ndk-build" ]; then
    ndk_build="$ndk_dir/build/ndk-build"
else
    ndk_build="$ndk_dir/ndk-build"
fi
test -x "$ndk_build" || { echo "Set M3_NDK to a usable Android NDK" >&2; exit 1; }
# AIDE's Clang 7 rejects recursive optional callbacks. Use current Clang with
# the NDK headers, static runtime and linker.
if [ -d "$ndk_dir/platforms" ] && [ -d "$ndk_dir/toolchains/llvm/prebuilt/linux-arm64" ]; then
    command -v "${M3_CLANGXX:-clang++}" >/dev/null || { echo "AIDE builds require a modern clang++" >&2; exit 1; }
    cat > "$tools_dir/ndk-clang.py" <<'PYCODE'
"""Use a modern compiler with AIDE's existing sysroot, headers and runtime."""
import os
import shutil
import sys

if len(sys.argv) < 2:
    raise SystemExit("ndk-clang.py requires the NDK compiler and its arguments")

cpp = "++" in os.path.basename(sys.argv[1])
compiler = os.environ.get("M3_CLANGXX" if cpp else "M3_CLANG", "clang++" if cpp else "clang")
binary = shutil.which(compiler)
if binary is None:
    raise SystemExit("Missing modern compiler: " + compiler)

args = [binary, "-mno-outline-atomics"]
if cpp:
    args.append("-nostdinc++")
source = iter(sys.argv[2:])
for arg in source:
    if arg == "-gcc-toolchain":
        args.append("--gcc-toolchain=" + next(source))
    else:
        args.append(arg)
os.execv(binary, args)
PYCODE
    export NDK_CCACHE="$python_bin $tools_dir/ndk-clang.py"
fi
"$ndk_build" -C "$cpp_dir" NDK_PROJECT_PATH="$cpp_dir" \
    APP_BUILD_SCRIPT="$cpp_dir/Android.mk" NDK_APPLICATION_MK="$cpp_dir/Application.mk" \
    NDK_OUT="$ndk_out/obj" NDK_LIBS_OUT="$ndk_out/libs" -j"${M3_JOBS:-4}" "$@"

if [ "$native_only" = true ]; then
    echo "Built $ndk_out/obj/local/arm64-v8a/libm3ui.a"
    exit 0
fi

r8jar="$tools_dir/r8-8.7.18.jar"
if [ ! -f "$r8jar" ]; then
    curl --fail --location --retry 2 --max-time 60 \
        https://dl.google.com/dl/android/maven2/com/android/tools/r8/8.7.18/r8-8.7.18.jar \
        -o "$r8jar.part"
    mv "$r8jar.part" "$r8jar"
fi
printf '%s  %s\n' 58366f77067207c39a17d469de7b05701d2877212a9c55201bcb0af43e59e903 "$r8jar" | sha256sum -c -
java_dir=$(mktemp -d "$apk_dir/android.XXXXXXXX")
trap 'rm -rf "$java_dir"' EXIT
"$python_bin" "$root_dir/tools/android_pkg.py" --src "$src_dir" --tools "$tools_dir" --work "$java_dir" \
    --aapt "$aapt_bin" --r8 "$r8jar" --apk "$apk_dir/unsigned.apk" --sdk "$sdk_jar"

# Android libraries live under lib/<abi>, not the NDK's staging layout.
"$python_bin" - "$apk_dir/unsigned.apk" "$ndk_out/libs/arm64-v8a/libm3demo.so" "$cpp_dir/m3/vendor" "$java_dir/classes.zip" <<'PY'
from pathlib import Path
import sys
import zipfile

apk_path, lib_path, vendor_dir, dex_file = sys.argv[1:]
vendor = Path(vendor_dir)
with zipfile.ZipFile(apk_path, "a") as target:
    target.write(lib_path, "lib/arm64-v8a/libm3demo.so", compress_type=zipfile.ZIP_DEFLATED)
    with zipfile.ZipFile(dex_file) as dex:
        for name in dex.namelist():
            if name.endswith(".dex"):
                target.writestr(name, dex.read(name), compress_type=zipfile.ZIP_DEFLATED)
    for pattern in (vendor / "notices.list").read_text().splitlines():
        for path in sorted(vendor.glob(pattern)):
            target.write(path, "META-INF/licenses/" + str(path.relative_to(vendor)), compress_type=zipfile.ZIP_DEFLATED)
    for notice in sorted((vendor / "fonts").iterdir()):
        target.write(notice, "META-INF/licenses/" + notice.name, compress_type=zipfile.ZIP_DEFLATED)
PY

apksig="$tools_dir/apksig-8.7.3.jar"
if [ ! -f "$apksig" ]; then
    curl --fail --location --retry 2 --max-time 60 \
        https://dl.google.com/dl/android/maven2/com/android/tools/build/apksig/8.7.3/apksig-8.7.3.jar \
        -o "$apksig.part"
    mv "$apksig.part" "$apksig"
fi
printf '%s  %s\n' c070ed1394629d74641aa0906f60b2ffa1ee77e6366a1f93437f59717b1aeb89 "$apksig" | sha256sum -c -

key_file=${M3_KEYSTORE:-"$HOME/.android/m3cpp-debug.jks"}
if [ ! -f "$key_file" ]; then
    mkdir -p "$(dirname -- "$key_file")"
    (umask 077; keytool -genkeypair -keystore "$key_file" -storetype JKS \
        -storepass android -keypass android -alias m3cpp -keyalg RSA -keysize 2048 \
        -validity 10000 -dname 'CN=m3cpp Development,O=Local,C=US' -noprompt)
fi
cat > "$tools_dir/SignApk.java" <<'JAVA'
import com.android.apksig.ApkSigner;
import com.android.apksig.ApkVerifier;
import java.io.File;
import java.io.FileInputStream;
import java.security.KeyStore;
import java.security.PrivateKey;
import java.security.cert.Certificate;
import java.security.cert.X509Certificate;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

// Build tooling only; this class is never packaged into the application.
public final class SignApk {
    public static void main(String[] args) throws Exception {
        if (args.length != 3) throw new IllegalArgumentException("SignApk input.apk output.apk debug.jks");
        KeyStore store = KeyStore.getInstance("JKS");
        try (FileInputStream input = new FileInputStream(args[2])) {
            store.load(input, "android".toCharArray());
        }
        PrivateKey key = (PrivateKey) store.getKey("m3cpp", "android".toCharArray());
        List<X509Certificate> certs = new ArrayList<>();
        for (Certificate cert : store.getCertificateChain("m3cpp")) certs.add((X509Certificate) cert);
        ApkSigner.SignerConfig signer = new ApkSigner.SignerConfig.Builder("m3cpp", key, certs).build();
        new ApkSigner.Builder(Collections.singletonList(signer))
            .setInputApk(new File(args[0]))
            .setOutputApk(new File(args[1]))
            .setMinSdkVersion(21)
            .setV1SigningEnabled(true)
            .setV2SigningEnabled(true)
            .setV3SigningEnabled(true)
            .setV4SigningEnabled(false)
            .setAlignmentPreserved(false)
            .setLibraryPageAlignmentBytes(16384)
            .setCreatedBy("m3cpp local build")
            .build().sign();
        ApkVerifier.Result result = new ApkVerifier.Builder(new File(args[1]))
            .setMinCheckedPlatformVersion(21).build().verify();
        if (!result.isVerified()) throw new IllegalStateException("APK verification failed: " + result.getAllErrors());
        System.out.println("APK signature verified: v1=" + result.isVerifiedUsingV1Scheme()
            + ", v2=" + result.isVerifiedUsingV2Scheme() + ", v3=" + result.isVerifiedUsingV3Scheme());
    }
}
JAVA
javac -cp "$apksig" -d "$tools_dir" "$tools_dir/SignApk.java"
java -cp "$apksig:$tools_dir" SignApk "$apk_dir/unsigned.apk" "$apk_file" "$key_file"
echo "Built $apk_file"
