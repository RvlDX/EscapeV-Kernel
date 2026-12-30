#!/usr/bin/env bash
set -euo pipefail

out=${1:-out}
boot="$out/arch/arm64/boot"
for option in KSU KPM KALLSYMS KALLSYMS_ALL; do
    grep -qx "CONFIG_${option}=y" "$out/.config" || { echo "Missing CONFIG_$option=y" >&2; exit 1; }
done
grep -qx '# CONFIG_KSU_SUSFS is not set' "$out/.config" || { echo 'Expected ES without SUSFS' >&2; exit 1; }
test -s "$boot/Image"
for sym in vfs_llseek filp_open kernel_read filp_close vmalloc kvfree \
           kallsyms_lookup_name kallsyms_on_each_symbol __arm64_sys_truncate \
           synchronize_rcu prepare_creds commit_creds; do
    grep -Eq " [tT] ${sym}$" "$out/System.map" || { echo "Missing KPM symbol: $sym" >&2; exit 1; }
done

work=$(mktemp -d "$boot/.kpm.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
base=https://raw.githubusercontent.com/SukiSU-Nova/SukiSU_patch/4ee085a39e/kpm
for file in kptools-linux kpimg; do
    if [[ -n ${KPM_TOOLS_DIR:-} ]]; then
        cp -- "$KPM_TOOLS_DIR/$file" "$work/$file"
    else
        curl -fsSL --retry 3 --proto '=https' "$base/$file" -o "$work/$file"
    fi
done
(
    cd "$work"
    sha256sum -c - <<'HASHES'
a6b912ca964d35427d7fbcd87273abac604970e9746fa0613362be971f07259d  kptools-linux
14fc6564fa092afe4a2293268cd061da64a20f61dc91396a404daf13d053f5ca  kpimg
HASHES
)
chmod 700 "$work/kptools-linux"
# Keep the per-build root key out of argv, logs and the distributed image.
python3 -c 'import secrets; print(secrets.token_hex(16), end="")' |
    "$work/kptools-linux" -p --root-skey-fd 0 -i "$boot/Image" \
        -k "$work/kpimg" -o "$work/Image.kpm" >/dev/null 2>&1 || {
        echo 'KPM patch failed' >&2
        exit 1
    }
test -s "$work/Image.kpm"
"$work/kptools-linux" -l -i "$work/Image.kpm" > "$work/info"
grep -qx 'patched=true' "$work/info" || { echo 'Missing KPM patch metadata' >&2; exit 1; }
mv -f -- "$work/Image.kpm" "$boot/Image.kpm"
