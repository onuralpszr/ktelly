<!--
SPDX-FileCopyrightText: 2026 Telly contributors
SPDX-License-Identifier: CC0-1.0
-->

# Releasing

Versions follow [semver](https://semver.org) and tags look like `v1.2.3`.

## 🔖 Make the release

```bash
scripts/bump-version.sh 0.6.0 "Short note about what changed"
git push origin main --follow-tags
```

- The script sets the version in `CMakeLists.txt`, the three RPM specs and the AppStream file, commits that and adds the tag.
- Pushing the tag starts the Release workflow: it checks the versions, runs CI and publishes the GitHub release with the tarball, RPMs, a Flatpak bundle and checksums.

## 📦 Where the specs live

| Spec | Used by |
|---|---|
| `packaging/rpm/telly.spec` | COPR, for Fedora and openSUSE |
| `packaging/fedora/telly.spec` | Fedora itself |
| `packaging/opensuse/telly.spec` | openSUSE Build Service, KDE:Extra and Tumbleweed |

## 🧪 COPR

```bash
copr-cli build-package thunderbirdtr/telly --name telly
copr-cli build-package thunderbirdtr/ktelly --name telly   # moves old Ktelly users over
```

COPR builds `main` with `make_srpm`. If the `COPR_WEBHOOK_URL` secret is set, the Release workflow starts the build by itself.

## 🦎 openSUSE Build Service

The package is `home:osezer/telly`, built for Tumbleweed and Leap 16.0.

```bash
cd ~/obs/home:osezer/telly
osc up
cp ~/Github/telly-rel/packaging/opensuse/{telly.spec,_service} .
rm -f telly-*.tar.gz
osc service manualrun            # downloads the new release tarball
osc vc -m "Update to 0.6.0"      # then list the changes
osc build openSUSE_Tumbleweed aarch64
osc addremove
osc commit -m "Update to 0.6.0"
osc results
```

## 🎩 Fedora

While the [review request](https://bugzilla.redhat.com/show_bug.cgi?id=2600011) is open:

```bash
spectool -g packaging/fedora/telly.spec
rpmbuild -bs --define "_sourcedir $PWD" --define "_srcrpmdir $PWD" packaging/fedora/telly.spec
scp packaging/fedora/telly.spec telly-*.src.rpm thunderbirdtr@fedorapeople.org:public_html/telly/
```

Then comment on the bug with only the Spec URL, the SRPM URL and the list of changes.
