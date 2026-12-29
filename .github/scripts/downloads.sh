#!/usr/bin/env bash
# Draws the README's download total and saves it under the "stats" tag, which holds
# one commit that is replaced each time. Run from the repository root.
# Needs GH_TOKEN, GITHUB_REPOSITORY, and Chrome, gh, jq, curl and python3 on the PATH.
set -euo pipefail

out=$(mktemp -d)
old='{"site": 0, "github": {}}'
if git fetch -q --depth=1 origin refs/tags/stats 2> /dev/null; then
  old=$(git show FETCH_HEAD:counts.json)
fi

# A count that can't be read keeps its last value, and a removed ZIP still counts.
site=$(curl -fsSL --retry 3 -A download-counter/1.0 https://www.magiskmodule.com/gameunlocker |
  grep -oE 'Downloads</small><strong[^>]*>[0-9,]+' | grep -oE '[0-9,]+$' | tr -d ,) ||
  { echo "::warning::Could not read the website's count"; site=0; }
github=$(gh api --paginate "repos/$GITHUB_REPOSITORY/releases" --jq '.[].assets[]' |
  jq -s '[.[] | select(.name | endswith(".zip")) | {(.id | tostring): .download_count}] | add // {}')
jq -n --argjson old "$old" --argjson site "$site" --argjson github "$github" '{
  site: ([$old.site, $site] | max),
  github: ($old.github + ($github | with_entries(.value = ([.value, $old.github[.key] // 0] | max))))
}' > "$out/counts.json"
total=$(jq '.site + ([.github[]] | add // 0)' "$out/counts.json")
[ "$total" -gt 0 ] || { echo "::error::No downloads were counted"; exit 1; }

python3 -m http.server 8000 --bind 127.0.0.1 > /dev/null 2>&1 &
trap 'kill %1' EXIT
curl -fsS --retry 5 --retry-connrefused -o /dev/null http://127.0.0.1:8000/docs/art/index.html

phones=$(((total + 50) / 100))
height=$((246 + 59 * ((phones + 22) / 23)))
for theme in light dark; do
  google-chrome --headless=new --disable-gpu --hide-scrollbars --force-device-scale-factor=2 \
    --default-background-color=00000000 --virtual-time-budget=5000 --window-size="830,$height" \
    --screenshot="$out/downloads-$theme.png" \
    "http://127.0.0.1:8000/docs/art/index.html?part=downloads&count=$total&theme=$theme" 2> /dev/null
  [ -s "$out/downloads-$theme.png" ] || { echo "::error::The $theme picture was not drawn"; exit 1; }
done

export GIT_INDEX_FILE="$out/index"
for file in counts.json downloads-light.png downloads-dark.png; do
  git update-index --add --cacheinfo "100644,$(git hash-object -w "$out/$file"),$file"
done
export GIT_AUTHOR_NAME='github-actions[bot]' GIT_COMMITTER_NAME='github-actions[bot]'
export GIT_AUTHOR_EMAIL='41898282+github-actions[bot]@users.noreply.github.com'
export GIT_COMMITTER_EMAIL=$GIT_AUTHOR_EMAIL
commit=$(git commit-tree "$(git write-tree)" -m "$total downloads")
git push -q --force origin "$commit:refs/tags/stats"
echo "$total downloads"
