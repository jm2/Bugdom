# Pending workflow changes

These are the new `FullCompileCheck.yml` and `ReleaseBuilds.yml`. They live here only
because the automation that prepared this branch may not write to `.github/workflows/`.
After review, a maintainer moves them into place, replacing the current workflows:

```
git mv -f .github/pending-workflows/FullCompileCheck.yml .github/workflows/FullCompileCheck.yml
git mv -f .github/pending-workflows/ReleaseBuilds.yml .github/workflows/ReleaseBuilds.yml
git rm .github/pending-workflows/README.md
git commit -m "Enable the new CI and release workflows"
```

Until then, the compile check and release builds described in BUILD.md do not run.
