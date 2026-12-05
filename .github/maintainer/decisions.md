# Decision log

## 2026-12-05: enable dependency graph and Dependabot security updates

The `Dependency review` workflow failed on every PR with `Forbidden` from the
dependency-review API because Dependabot alerts and the dependency graph were
off. Enabled vulnerability alerts and automated security fixes in repo
settings. The workflow itself was unchanged.

## 2026-12-05: docs update in every commit

Documentation must be updated in the same commit as the change it describes.
Recorded in CONTRIBUTING.md and as a PR template checkbox.

## 2026-12-05: commit maintainer state

Maintainer state lives in `.github/maintainer/` and is committed.
