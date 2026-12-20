#!/usr/bin/env bash
set -euo pipefail

mode="${1:---all}"
repo_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"

usage() {
    echo "Usage: $0 [--all|--static|--firmware]" >&2
}

run_static_checks() {
    local actionlint_bin

    # This product fork intentionally omits the upstream repository's complete
    # bilingual documentation tree. Keep release-critical file, action pin,
    # secret and conflict checks without making absent upstream docs a blocker.
    python3 tools/check_repo.py --firmware-fork

    actionlint_bin="${ACTIONLINT_BIN:-}"
    if [[ -z "${actionlint_bin}" ]]; then
        actionlint_bin="$(command -v actionlint || true)"
    fi
    if [[ -z "${actionlint_bin}" || ! -x "${actionlint_bin}" ]]; then
        actionlint_bin="$(bash tools/install-actionlint.sh)"
    fi
    "${actionlint_bin}" -color .github/workflows/*.yml

    bash tools/test-host.sh

}

run_firmware_checks() (
    local validation_build_dir

    if ! command -v idf.py >/dev/null 2>&1; then
        echo "ERROR: idf.py is not available; activate ESP-IDF 5.5.3 first." >&2
        return 1
    fi

    validation_build_dir="$(mktemp -d /tmp/ai-passport-firmware.XXXXXX)"
    trap 'case "${validation_build_dir}" in /tmp/ai-passport-firmware.*) rm -rf -- "${validation_build_dir}" ;; esac' EXIT

    SDKCONFIG_DEFAULTS="${repo_root}/sdkconfig.defaults" \
        idf.py -B "${validation_build_dir}" \
        -D "SDKCONFIG=${validation_build_dir}/sdkconfig" \
        -D PASSPORT_PUBLIC_RELEASE=ON -D PASSPORT_MUSE_USE_JOLLYBOT=ON \
        -D "PASSPORT_LOCALE=${PASSPORT_LOCALE:-zh-CN}" build
    idf.py -B "${validation_build_dir}" merge-bin \
        -o "${validation_build_dir}/FoloToy-AI-Passport-full.bin"
    python3 tools/verify_firmware.py "${validation_build_dir}" --public
    for image in FoloToy-AI-Passport-full.bin passport-os.bin; do
        (cd "${validation_build_dir}" && sha256sum "$image" > "$image.sha256")
    done
    mkdir -p "${repo_root}/build/verified-firmware"
    local version suffix=""
    version="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["project_version"])' "${validation_build_dir}/project_description.json")"
    if [[ "${PASSPORT_LOCALE:-zh-CN}" == zh-TW ]]; then suffix="-zh-TW"; fi
    for kind in app full; do
        image=passport-os.bin
        if [[ "$kind" == full ]]; then image=FoloToy-AI-Passport-full.bin; fi
        install -m 0644 "${validation_build_dir}/$image" \
            "${repo_root}/build/verified-firmware/FoloToy-AI-Passport-v${version}${suffix}-$kind.bin"
    done
    (cd "${repo_root}/build/verified-firmware" && sha256sum FoloToy-AI-Passport-v*.bin > SHA256.txt)
    if [[ -n "$suffix" ]]; then return 0; fi
    for image in FoloToy-AI-Passport-full.bin passport-os.bin; do
        install -m 0644 "${validation_build_dir}/$image" "${validation_build_dir}/$image.sha256" \
            "${repo_root}/build/verified-firmware/"
    done
    echo "Firmware build: PASS"
)

cd "${repo_root}"
case "${mode}" in
    --all)
        run_static_checks
        run_firmware_checks
        ;;
    --static)
        run_static_checks
        ;;
    --firmware)
        run_firmware_checks
        ;;
    *)
        usage
        exit 2
        ;;
esac
