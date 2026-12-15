# SPDX-FileCopyrightText: 2026 Telly contributors
# SPDX-License-Identifier: CC0-1.0
#
# COPR runs "make -f .copr/Makefile srpm outdir=... spec=..." in a fresh clone.

spec ?= packaging/rpm/telly.spec
outdir ?= .

srpm:
	dnf -y install git rpm-build
	git config --global --add safe.directory "$$(pwd)"
	version=$$(rpmspec -q --srpm --qf '%{version}' $(spec)); \
	git archive --prefix=telly-$$version/ -o $(outdir)/telly-$$version.tar.gz HEAD; \
	rpmbuild -bs --define "_sourcedir $(outdir)" --define "_srcrpmdir $(outdir)" $(spec)
