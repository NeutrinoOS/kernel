#!/usr/bin/env bash
set -euo pipefail

architecture="${1:-x86_64}"
if [[ "$#" -gt 0 ]]; then shift; fi
boundary_roots=(src/kernel src/drivers src/fs src/net src/lib src/platform "$@")
architecture_root="src/arch/${architecture}"
contract_manifest="${architecture_root}/port.contract"

required=(
    arch.mk
    linker.ld
    port.contract
)

failed=0
for path in "${required[@]}"; do
    if [[ ! -f "${architecture_root}/${path}" ]]; then
        printf 'architecture %s is missing %s\n' \
            "${architecture}" "${architecture_root}/${path}" >&2
        failed=1
    fi
done

if [[ -f "${contract_manifest}" ]]; then
    while IFS= read -r path || [[ -n "${path}" ]]; do
        path="${path%%#*}"
        path="${path#"${path%%[![:space:]]*}"}"
        path="${path%"${path##*[![:space:]]}"}"
        if [[ -z "${path}" ]]; then
            continue
        fi
        if [[ "${path}" == /* || "${path}" == *".."* ]]; then
            printf 'architecture %s has invalid contract path %s\n' \
                "${architecture}" "${path}" >&2
            failed=1
            continue
        fi
        if [[ ! -f "${architecture_root}/${path}" ]]; then
            printf 'architecture %s is missing contract implementation %s\n' \
                "${architecture}" "${architecture_root}/${path}" >&2
            failed=1
        fi
    done < "${contract_manifest}"
fi

if direct_includes="$({
    rg -n '#include[[:space:]]*[<"][^">]*arch/' \
        "${boundary_roots[@]}" || true
})" && [[ -n "${direct_includes}" ]]; then
    printf '%s\n' 'OS code must include platform contracts, not arch headers:' >&2
    printf '%s\n' "${direct_includes}" >&2
    failed=1
fi

if inline_assembly="$({
    rg -n '(^|[^[:alnum:]_])(__asm__|asm)[[:space:]]*(volatile[[:space:]]*)?\(' \
        "${boundary_roots[@]}" || true
})" && [[ -n "${inline_assembly}" ]]; then
    printf '%s\n' 'Inline assembly belongs in the selected architecture:' >&2
    printf '%s\n' "${inline_assembly}" >&2
    failed=1
fi

# Register names must stay in native implementations, including identifiers
# such as paging_*_cr3 and Task::cr3. Shared contracts use opaque handles.
if register_names="$({
    rg -ni '(^|[^[:alnum:]])cr3([^[:alnum:]]|$)' \
        "${boundary_roots[@]}" || true
})" && [[ -n "${register_names}" ]]; then
    printf '%s\n' 'Shared code must use address-space handles, not native register names:' >&2
    printf '%s\n' "${register_names}" >&2
    failed=1
fi

if [[ "${failed}" -ne 0 ]]; then
    exit 1
fi

printf 'architecture boundary valid for %s\n' "${architecture}"
