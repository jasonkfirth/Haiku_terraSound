#!/usr/bin/env bash

#
#     Project: Haiku Terra Sound
#     --------------------------
#
#     File: clone_haiku_sources.sh
#
#     Purpose:
#
#         Fetch or update the official Haiku and buildtools source trees used
#         for Terra sound-driver research and Haiku audio driver builds.
#
#     Responsibilities:
#
#         - clone the upstream Haiku tree when it is missing
#         - clone the upstream buildtools tree when it is missing
#         - fast-forward existing checkouts when they already exist
#
#     This file intentionally does NOT contain:
#
#         - audio driver staging logic
#         - build commands
#         - host package installation
#

set -euo pipefail
IFS=$'\n\t'


# --------------------------------------------------------------------------- #
# Configuration                                                               #
# --------------------------------------------------------------------------- #

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
DOWNLOAD_ROOT="${REPO_ROOT}/third_party/upstream"

HAIKU_SOURCE_DIR="${DOWNLOAD_ROOT}/haiku"
BUILDTOOLS_SOURCE_DIR="${DOWNLOAD_ROOT}/buildtools"

HAIKU_REMOTE_URL="${HAIKU_REMOTE_URL:-https://review.haiku-os.org/haiku.git}"
BUILDTOOLS_REMOTE_URL="${BUILDTOOLS_REMOTE_URL:-https://review.haiku-os.org/buildtools.git}"


# --------------------------------------------------------------------------- #
# Logging                                                                     #
# --------------------------------------------------------------------------- #

log()
{
	printf '[clone-haiku] %s\n' "$*"
}


die()
{
	printf '[clone-haiku] error: %s\n' "$*" >&2
	exit 1
}


# --------------------------------------------------------------------------- #
# Git helpers                                                                 #
# --------------------------------------------------------------------------- #

clone_or_update_repo()
{
	local remote_url="$1"
	local target_dir="$2"

	if [[ -d "${target_dir}/.git" ]]; then
		log "Updating $(basename "${target_dir}")"
		git -C "${target_dir}" pull --ff-only
		return
	fi

	log "Cloning ${remote_url}"
	mkdir -p "$(dirname "${target_dir}")"
	git clone --depth 1 "${remote_url}" "${target_dir}"
}


# --------------------------------------------------------------------------- #
# Main                                                                        #
# --------------------------------------------------------------------------- #

main()
{
	command -v git >/dev/null 2>&1 || die "git is required"

	clone_or_update_repo "${HAIKU_REMOTE_URL}" "${HAIKU_SOURCE_DIR}"
	clone_or_update_repo "${BUILDTOOLS_REMOTE_URL}" "${BUILDTOOLS_SOURCE_DIR}"
}


main "$@"

# end of clone_haiku_sources.sh
