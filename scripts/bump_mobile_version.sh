#!/bin/bash
# Auto-increment mobile app version in pubspec.yaml
# Usage: scripts/bump_mobile_version.sh [major|minor|patch] (default: patch)
set -e

PUBSPEC="$(dirname "$0")/../mobile/pubspec.yaml"
BUMP="${1:-patch}"

# Read current version: e.g. "2.5.6+256"
CURRENT=$(grep '^version:' "$PUBSPEC" | sed 's/version: //')
NAME="${CURRENT%+*}"   # 2.5.6
BUILD="${CURRENT#*+}"  # 256

IFS='.' read -r MAJOR MINOR PATCH <<< "$NAME"

case "$BUMP" in
    major) MAJOR=$((MAJOR+1)); MINOR=0; PATCH=0 ;;
    minor) MINOR=$((MINOR+1)); PATCH=0 ;;
    patch) PATCH=$((PATCH+1)) ;;
    *) echo "Usage: $0 [major|minor|patch]"; exit 1 ;;
esac

NEW_BUILD=$((BUILD+1))
NEW_VERSION="${MAJOR}.${MINOR}.${PATCH}+${NEW_BUILD}"

sed -i "s/^version: .*/version: ${NEW_VERSION}/" "$PUBSPEC"
echo "Bumped: ${CURRENT} → ${NEW_VERSION}"
