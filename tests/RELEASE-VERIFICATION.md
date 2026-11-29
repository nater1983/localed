# localed 0.2.3 release verification

Run on a Slackware test machine. Do not install the maintenance package on a
machine that must retain another localed release.

## Build and translation checks

From the source tree:

```sh
meson setup build-release --buildtype=release --prefix=/usr
meson compile -C build-release
ninja -C build-release localed-pot
git diff -- po/localed.pot
meson test -C build-release --print-errorlogs
python3 tests/test-security-auth.py . build-release
python3 tests/test-localectl.py
python3 tests/test-slackbuild-security.py
```

The POT should contain the existing policy strings and the newly marked
filesystem snapshot diagnostics. Commit the actual gettext regeneration if
it differs from the checked-in template. Do not claim a translation is
complete simply because it builds.

Build a package as root without installing it:

```sh
bash localed.SlackBuild
tar -tf /tmp/localed-0.2.3-x86_64-1rdlnx.txz
```

Check that the package contains the daemon, Bash client, corrected vendor
rule, policy, manuals and translations. Check the SlackBuild exit status
and package linter results separately.

## Live authorization checks

Install the package only on the designated test host, using Slackware's
upgradepkg, and restart the existing localed instance so D-Bus activation
uses the new binary. Check that the previous unconditional vendor rule was
replaced at its original path and inspect any local administrator overrides.

From an active, non-root desktop session in the configured group, with no
cached authorization, issue a deliberately invalid locale assignment:

```sh
gdbus call --system --dest org.freedesktop.locale1 \
  --object-path /org/freedesktop/locale1 \
  --method org.freedesktop.locale1.SetLocale "['INVALID=bad']" false
```

Expect authorization denial or InteractiveAuthorizationRequired without
a prompt. If authentication was already retained, the result can instead be
InvalidArgs. Repeat with true and cancel the authentication prompt: no
configuration must change. Repeat with true and authenticate: the invalid
assignment must still be rejected. Do not use a valid partial SetLocale
request for this check because it replaces the entire locale assignment set.

Repeat an analogous invalid keyboard request for set-keyboard authorization.
Use the appropriate administrator identity and a functioning Polkit agent.
Record the results rather than assuming successful authentication from the
installed rule alone.

## AccountsService observation

On the test host record checksums and metadata of existing locale and keyboard
configuration files before changing a per-user language in the desktop UI or
through AccountsService. Record absent files as absent. Verify the user
preference actually changes and that localed logs observation without writing
system defaults. Restore the original user preference and repeat the checks.
The system locale and keyboard files must remain unchanged throughout.

## Release gate

Record actual package and installed runtime outcomes in ChangeLog.md, change
the 0.2.3 heading from Unreleased to the actual release date, and commit the
final documentation/POT changes before creating the annotated tag on 0.2.0.
