# Governance

trigger6 is a small project with one maintainer. This page says who has access to what, and who does what.

## Project members

| Member | Role |
|---|---|
| [nvaert1986](https://github.com/nvaert1986) | Maintainer |

Everyone else who reports issues, tests on hardware or sends pull requests is a **contributor**. Contributors need
no access to the repository: see [CONTRIBUTING.md](CONTRIBUTING.md).

## Roles and responsibilities

**Maintainer**

* reviews and merges pull requests, and decides on the project's direction;
* makes releases: version, tag, release notes and the packages on the release page;
* handles security reports as described in [SECURITY.md](SECURITY.md), and publishes security advisories;
* answers issues, keeps the documentation, tests and CI working, and maintains the Gentoo overlay;
* keeps this page up to date when access changes.

**Contributors** report bugs, test on their hardware and propose changes through pull requests, following
[CONTRIBUTING.md](CONTRIBUTING.md).

Decisions are made by the maintainer, in public where possible (issues and pull requests). If the project gains more
members, write access is given only to regular contributors who ask for it, with the lowest role that does the job,
and they are added to the tables on this page.

## Access to sensitive resources

| Resource | What access allows | Who has it |
|---|---|---|
| GitHub repository [trigger6-kernel-module](https://github.com/nvaert1986/trigger6-kernel-module), admin | Settings, rulesets, collaborators, private vulnerability reports, security advisories | nvaert1986 |
| Releases (tags and release assets) | Publishing the source and the `.deb`, `.rpm` and Arch packages users install | nvaert1986 |
| GitHub repository [trigger6-overlay](https://github.com/nvaert1986/trigger6-overlay), admin | The Gentoo ebuild users install | nvaert1986 |
| GitHub Actions | Runs the checks; holds **no secrets**, and its token is read-only | (no person) |

There are no other sensitive resources: no package registry accounts, no signing keys and no servers. The default
branch accepts changes only through pull requests whose CI checks pass; nobody, including the maintainer, can push to
it directly, force-push it or delete it.
