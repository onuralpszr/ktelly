<!--
SPDX-FileCopyrightText: 2026 Ktelly contributors
SPDX-License-Identifier: CC0-1.0
-->

# Releasing

Versions follow [semver](https://semver.org) and tags look like `v1.2.3`.

## Making a release

```bash
scripts/bump-version.sh 0.2.0 "Short note about what changed"
git push origin main --follow-tags
```

The script sets the version in `CMakeLists.txt`, the RPM spec and the AppStream file, commits that and adds the tag.

Pushing the tag starts the Release workflow. It checks that all versions match the tag, runs the full CI, and publishes a GitHub release with the source tarball, Fedora and openSUSE RPMs, a Flatpak bundle and checksums. When the secrets below are set, it also starts the COPR and openSUSE builds.

## COPR setup (one time)

1. Sign in at [copr.fedorainfracloud.org](https://copr.fedorainfracloud.org) and create a project named `ktelly`. Pick the Fedora releases and architectures you want.
2. In the project, open Packages, then New package, and choose SCM.
   * Package name: `ktelly`
   * Clone URL: `https://github.com/onuralpszr/ktelly.git`
   * Committish: `main`
   * Spec file: `packaging/rpm/ktelly.spec`
   * Build SRPM with: `make_srpm`
3. Open Settings, then Integrations, and copy the custom webhook URL. It ends with `/ktelly/`.
4. On GitHub, add it as a repository secret named `COPR_WEBHOOK_URL`.

## openSUSE Build Service setup (one time)

1. Sign in at [build.opensuse.org](https://build.opensuse.org). Your home project is `home:<your user>`.
2. Install `osc` and create the package:

   ```bash
   osc checkout home:<your user>
   cd home:<your user>
   osc mkpac ktelly
   cp ~/Github/ktelly/packaging/obs/_service ktelly/
   cd ktelly
   osc add _service
   osc commit -m "Add ktelly"
   ```

3. In the web page of the project, open Repositories and add openSUSE Tumbleweed (and Leap or Slowroll if you like).
4. Create a token that can only refresh this package, and add the string it prints as a GitHub secret named `OBS_TOKEN`:

   ```bash
   osc token --create --operation runservice home:<your user> ktelly
   ```
