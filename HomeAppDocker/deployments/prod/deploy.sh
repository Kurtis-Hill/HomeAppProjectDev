#!/usr/bin/env bash
# Deploys HomeApp from this folder. Used by GitHub Actions and safe to run by hand.
#
#   ./deploy.sh            Redeploy the tag already in .env (pulls it again first)
#   ./deploy.sh <tag>      Deploy that tag, e.g. a commit like 5cc788b, or "latest"
#   ./deploy.sh --status   Show which images are running
#
# The tag is saved as IMAGE_TAG in .env, so the server always knows what it's on.

set -euo pipefail
cd "$(dirname "$0")"

compose() { docker compose "$@"; }

if [ ! -f .env ]; then
  echo "Missing .env - copy .env.example to .env and fill it in." >&2
  exit 1
fi

if [ "${1:-}" = "--status" ]; then
  echo "IMAGE_TAG in .env: $(grep '^IMAGE_TAG=' .env | cut -d= -f2-)"
  compose images
  exit 0
fi

# A tag given on the command line wins over .env (Compose prefers the shell's value)
if [ -n "${1:-}" ]; then
  export IMAGE_TAG="$1"
else
  IMAGE_TAG="$(grep '^IMAGE_TAG=' .env | cut -d= -f2- || true)"
  export IMAGE_TAG
fi

if [ -z "$IMAGE_TAG" ]; then
  echo "No IMAGE_TAG in .env. Run: ./deploy.sh <tag>" >&2
  exit 1
fi

echo "Deploying images tagged: $IMAGE_TAG"
# Always pull, so an old local copy of a tag (especially "latest") is never reused.
# If the tag doesn't exist this fails here, before .env or any container is changed.
compose pull

# Save the tag only once its images are here, so .env always names a tag that works
if grep -q '^IMAGE_TAG=' .env; then
  sed -i "s/^IMAGE_TAG=.*/IMAGE_TAG=$IMAGE_TAG/" .env
else
  echo "IMAGE_TAG=$IMAGE_TAG" >> .env
fi

# --wait fails the deploy if any container doesn't become healthy
compose up -d --remove-orphans --wait --wait-timeout 900
compose images

# Remove superseded images to save space
docker image prune -f > /dev/null
echo "Done: running $IMAGE_TAG"
