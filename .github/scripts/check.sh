#!/usr/bin/env bash
# Checks that need no Android toolchain. Run from the repository root.
set -uo pipefail

failed=0
fail() {
  echo "::error::$1"
  failed=1
}

echo "Release metadata"
version=$(sed -n 's/^version=//p' module.prop)
code=$(sed -n 's/^versionCode=//p' module.prop)
zip_path="/$version/GameUnlocker_$version.zip"
[[ $version =~ ^v[0-9]+\.[0-9]+\.[0-9]+(-[a-z]+\.[0-9]+)?$ ]] || fail "module.prop has an odd version: $version"
jq -e --arg version "$version" --arg code "$code" --arg zip "$zip_path" '
  .version == $version and .versionCode == ($code | tonumber) and (.zipUrl | endswith($zip))
' release.json > /dev/null || fail "release.json does not match module.prop ($version, $code)"
[[ $(grep -m1 '^## ' changelog.md) == "## $version "* ]] || fail "changelog.md does not start with $version"

echo "Config"
for file in common/config.json cloud_profiles.json; do
  jq -e '
    . as $config
    | (.profiles | length > 0)
    and all(.routing_rules[]?; .profile as $name | $config.profiles | has($name))
  ' "$file" > /dev/null || fail "$file is not valid, or a rule uses a missing profile"
done

echo "Shell scripts"
# Android's sh stops at the first CRLF line, and a broken boot script is hard to recover from.
scripts=(customize.sh uninstall.sh common/*.sh webroot/cgi-bin/*.sh .github/scripts/*.sh META-INF/com/google/android/update-binary)
for file in "${scripts[@]}"; do
  bash -n "$file" || fail "$file has a syntax error"
  if grep -q $'\r' "$file"; then fail "$file has CRLF line endings"; fi
done
shellcheck --severity=error "${scripts[@]}" || fail "shellcheck found errors"

echo "Boot safety"
[ ! -e system.prop ] && [ ! -e common/system.prop ] || fail "system.prop must not come back, it caused bootloops"

echo "WebUI"
for file in webroot/js/*.js; do
  node --check --input-type=module < "$file" || fail "$file has a syntax error"
done
# Root managers use api.js and browsers use api.sh, so both need the same actions.
diff <(sed -n 's/^  async \([a-z_]*\)(.*/\1/p' webroot/js/api.js | sort) \
     <(sed -n 's/.*"\$ACTION" = "\([a-z_]*\)".*/\1/p' webroot/cgi-bin/api.sh | sort) ||
  fail "webroot/js/api.js and webroot/cgi-bin/api.sh have different actions"

[ "$failed" -eq 0 ] && echo "All checks passed"
exit "$failed"
