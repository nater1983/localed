# localed

> **Release candidate: `0.4.rc1`** — follow-up candidate for the `0.4.0` release on the `0.4.0` development branch. The previously published `0.4.rc` candidate was superseded by this documentation and package-metadata correction. No runtime behavior changes are included.

A lightweight implementation of the `org.freedesktop.locale1` D-Bus service
(`localed`) for Slackware and other non-systemd Linux distributions. It
provides system locale and keyboard configuration through the standard
locale1 D-Bus interface, without depending on systemd.

The daemon follows the same general service pattern as
[nater1983/hostnamed](https://github.com/nater1983/hostnamed).

## Features

- Implements the `org.freedesktop.locale1` D-Bus interface.
- Reads and writes Slackware's locale and keyboard configuration files.
- Uses atomic file updates and transactional rollback for multi-file changes.
- Watches configuration files with inotify and emits D-Bus
  `PropertiesChanged` notifications when values change.
- Validates Xorg XKB configuration before accepting or reporting values.
- Uses Polkit for authorization, with a configurable privileged group
  (default: `wheel`).
- Does not require systemd, elogind, AccountsService or any desktop environment.
- System configuration changes require authorized locale1 requests; personal
  desktop settings remain owned by the desktop.

Desktop integration is maintained separately in the [localed-desktop source tree](https://github.com/nater1983/localed-desktop).
It is not part of the core daemon.

### Optional desktop companion

After acquiring the locale1 bus name, `localed` checks its configured
libexec directory for `localed-input-sources-helper` (normally
`/usr/libexec/localed-input-sources-helper`), provided by the separate
localed-desktop package. If installed as a trusted root-owned
executable in a root-owned, non-writable-by-other-users directory tree,
localed starts it in observation-only mode. It does not search PATH or
follow symbolic links in that path. If the executable is absent, unsafe,
or fails to launch, the core locale1 service continues normally. No
restart timer is scheduled if the companion exits; detection is repeated
on the next locale1 ownership acquisition or daemon restart.

The core stops its owned companion on shutdown or loss of locale1 ownership.
The installed helper is a single executable: the core starts it with
`--managed-companion`, and it invokes itself with `--session-worker`
after dropping to the verified desktop session user. Desktop selection
and worker lifecycle remain in the companion package. No desktop build or
runtime dependencies are added to localed.

To disable automatic companion startup, launch localed with
`--no-desktop-companion`. Do not run an independently managed companion at
the same time as the automatically started one. Automatic discovery does
not enable synchronization of personal desktop settings to system defaults.
Upgrade or remove legacy integrated input-sources helpers before using
this feature; older binaries with the same name are not compatible.

### Idle termination

Core-only localed exits cleanly after 30 seconds without incoming D-Bus
method calls or pending authorization, and is started again by D-Bus
activation. The timeout is measured on a monotonic clock. Pending file
resynchronization, reconnection and an owned desktop companion inhibit
idle exit. A managed companion keeps the daemon resident for that
ownership session, even if the companion exits early; there is no
automatic respawn loop.

The timeout is fixed internally, with no command-line option or defaults
file. Final shutdown cancels pending PolicyKit checks and drains their
local completion callbacks without waiting for remote authorization replies.
The timer checks at roughly one-second intervals. No systemd dependency
is introduced. Private-bus tests exercise reactivation and read-only
requests; they do not modify system configuration.

## Native localectl client

The C implementation uses GLib/GIO and typed D-Bus calls to query and
change system settings. The daemon remains responsible for authorization,
validation and privileged filesystem operations. The client requires no
systemd or desktop libraries.

All ten upstream command names are supported for local operations:

| Command | Purpose |
|---|---|
| `status` (default) | Read locale and keyboard properties in one D-Bus request |
| `list-locales [FILTER]` | Enumerate installed glibc locales using `/usr/bin/locale -a` |
| `set-locale LOCALE\|KEY=value [...]` | Set locale assignments |
| `list-keymaps [FILTER]` | Enumerate installed console keymaps |
| `set-keymap KEYMAP [TOGGLE]` | Set console keymap and optional toggle |
| `set-x11-keymap LAYOUT [MODEL [VARIANT [OPTIONS]]]` | Set XKB configuration |
| `list-x11-keymap-models [FILTER]` | List XKB models |
| `list-x11-keymap-layouts [FILTER]` | List XKB layouts |
| `list-x11-keymap-variants [LAYOUT] [FILTER]` | List variants, optionally by layout |
| `list-x11-keymap-options [FILTER]` | List XKB option codes and group headings |

The localed extension `unset-locale KEY [...]` removes named variables.
Omitted X11 model, variant and options retain the values from a single
D-Bus snapshot; explicit empty arguments clear fields. This differs from
upstream's omitted-field behavior and is not an atomic compare-and-set
operation. An omitted console toggle clears the toggle.

Supported options include `--version`, `--help`, `--no-convert`,
`--no-ask-password`, `-l/--full` and `--no-pager`. Output is always
untruncated. Remote host and container transport (`-H/--host` and
`-M/--machine`) is unsupported and explicitly rejected, never redirected
to the local system. Interactive writes rely on an existing Polkit agent;
the client does not start its own terminal authentication agent.

List commands page terminal output through a fixed /usr/bin/less executable
in secure mode with a restricted environment. User pager commands and hooks
are ignored. When less is absent, output is redirected, or --no-pager is
specified, lists are printed directly. Status is always unpaged.

Meson builds the C client at `build/src/localectl/localectl` and installs
it under `bindir` (normally `/usr/bin/localectl` with `--prefix=/usr`).
The legacy Bash client has been removed. Upgrade the daemon and client together.

## Dependencies

| Library / service | pkg-config name | Minimum version / requirement |
|---|---|---|
| GLib / GIO | `glib-2.0`, `gio-2.0`, `gio-unix-2.0` | 2.56 |
| Polkit | `polkit-gobject-1` | 0.113 |
| libxkbcommon | `xkbcommon` | 0.8.0 |
| XKB rules | — | xkeyboard-config installed data |
| D-Bus daemon | — | Runtime requirement |
| glibc locale utility | — | Native locale enumeration |
| less | — | Optional native list pager |
| Python 3 | — | Development tests only |

The daemon is activated by `dbus-daemon` through D-Bus system-service
activation (`[D-BUS Service]`). There is no systemd dependency.
On Debian/Ubuntu:

```sh
apt install libglib2.0-dev libpolkit-gobject-1-dev libxkbcommon-dev xkb-data \
            meson ninja-build pkg-config
```

On Fedora/RHEL:

```sh
dnf install glib2-devel polkit-devel libxkbcommon-devel xkeyboard-config \
            meson ninja-build pkg-config
```

## Building

Build the standalone system configuration daemon and native client:

```sh
meson setup build
meson compile -C build
```

Automated tests are disabled by default and can be enabled for development
or package validation:

```sh
meson setup build-tests -Dtests=true
meson compile -C build-tests
meson test -C build-tests --print-errorlogs
```

The D-Bus test executable automatically creates a private configuration
directory for each fixture under the build's tests directory, independently
of the daemon's configured paths. No manual path overrides are necessary.
The production daemon retains its normal configuration paths even with
`-Dtests=true`. The external private-bus reconnect shell harness starts a
real daemon; use a separately configured daemon with isolated paths for
that harness.

Native CLI integration tests use a private D-Bus service and a pseudo-terminal;
Python 3 is needed only when tests are enabled. For memory checks:

```sh
meson setup build-asan --buildtype=debug -Db_sanitize=address,undefined -Dtests=true
meson compile -C build-asan
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:strict_string_checks=1 \
UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
meson test -C build-asan --print-errorlogs
```

The SlackBuild enables the test targets and runs the suite before installing
the package. It verifies the installed native client is an ELF executable
with the expected permissions and version. Test executables are not installed
into the resulting package. To verify a staged install without changing the host:

```sh
stage=$(mktemp -d)
meson install -C build --destdir "$stage"
# For a build configured with --prefix=/usr and the default bindir:
python3 tests/test-localectl-install.py build/src/localectl/localectl "$stage/usr/bin/localectl"
rm -rf -- "$stage"
```

### Common Meson options

Install under `/usr` instead of `/usr/local`:

```sh
meson setup build --prefix=/usr
```

Override the D-Bus service directory explicitly:

```sh
meson setup build -Ddbus_system_service_dir=/usr/share/dbus-1/system-services
```

Override locale and keyboard file paths (Slackware defaults shown):

```sh
meson setup build \
    -Drc_keymap=/etc/rc.d/rc.keymap \
    -Dlang_sh=/etc/profile.d/lang.sh \
    -Dprivileged-group=wheel \
    -Dx11_keyboard_conf=/etc/X11/xorg.conf.d/00-keyboard.conf
```

## Installing

```sh
meson install -C build
```

For a system-wide installation, configure with `--prefix=/usr` and install
with the required privileges.

The daemon is installed under `libexecdir` (normally `/usr/libexec/localed`).
The `localectl` client is installed under `bindir`. The optional desktop helper is installed separately by localed-desktop.

## D-Bus interface quick reference

Read the `Locale` property:

```sh
busctl get-property org.freedesktop.locale1 \
       /org/freedesktop/locale1 org.freedesktop.locale1 Locale
```

Set the system locale (may trigger a Polkit prompt):

```sh
busctl call org.freedesktop.locale1 \
       /org/freedesktop/locale1 org.freedesktop.locale1 \
       SetLocale asb 1 LANG=en_US.UTF-8 true
```

Set the X11 keyboard layout:

```sh
busctl call org.freedesktop.locale1 \
       /org/freedesktop/locale1 org.freedesktop.locale1 \
       SetX11Keyboard ssssbb us pc105 "" "" false true
```

Set the console keymap and convert to X11:

```sh
busctl call org.freedesktop.locale1 \
       /org/freedesktop/locale1 org.freedesktop.locale1 \
       SetVConsoleKeyboard ssbb us "" true true
```

## Files managed

| File | Property / purpose |
|---|---|
| `/etc/profile.d/lang.sh` | `Locale` (array of `KEY=value`) |
| `/etc/profile.d/lang.csh` | C-shell companion locale settings (written alongside `lang.sh`) |
| `/etc/rc.d/rc.keymap` | `VConsoleKeymap` |
| `/etc/rc.d/rc.keymap.toggle` | `VConsoleKeymapToggle` |
| `/etc/X11/xorg.conf.d/00-keyboard.conf` | `X11Layout`, `X11Model`, `X11Variant`, `X11Options` |

The configured files are watched with inotify; `localed` re-reads them and
emits `PropertiesChanged` when their values change. The locale property is
read from Slackware's `lang.sh` script (falling back to `lang.csh` only
when `lang.sh` is absent), not `/etc/locale.conf`. Both scripts are watched. The console
keymap is managed through Slackware's `rc.keymap` script, not
`/etc/vconsole.conf`.

Managed configuration files must be regular files (not symbolic links,
FIFOs or devices), at most 1 MiB each. Reads reject embedded NUL bytes.
This prevents special-file blocking and unbounded configuration reads;
keep the configured directories administrator-owned and non-writable by
unprivileged users.

## System locale updates

The bundled `localectl` uses standard `SetLocale` for ordinary locale
updates and merges unspecified variables from existing configuration:

```sh
localectl set-locale LANG=en_US.UTF-8
localectl set-locale LC_COLLATE=C
localectl set-locale LC_COLLATE=
localectl unset-locale LC_COLLATE
```

The final two commands are equivalent. Standard `SetLocale` follows the
systemd v262 source: merge existing values, derive LANGUAGE when applicable,
and remove redundant assignments equal to LANG. Empty values and duplicate
keys are rejected by that standard method. A single bare locale is supported.

The client routes requests containing empty assignments or explicit LANGUAGE
preferences through the explicitly nonstandard `UpdateLocale` extension, which
preserves unspecified assignments and can remove named keys from both
scripts. The entire request uses one method, not multiple calls.
Both methods read snapshots after Polkit authorization and update both
scripts transactionally without inventing C-shell-only LC_COLLATE defaults.
Upgrade the daemon and bundled client together. Requested locale names are
checked against installed glibc locales using `newlocale()` without changing
the daemon's process locale. C and POSIX are always accepted. The
`UpdateLocale` LANGUAGE extension validates colon-separated translation
preferences syntactically rather than requiring each language to be an
installed glibc locale. Explicit removals and existing unspecified settings
are preserved. Missing locales are rejected; localed does not generate
locales automatically.

### System locale inheritance

The login shell or session launcher is responsible for inheriting system
locale settings from the native Slackware profile scripts. Localed stores
LANG, LANGUAGE and all twelve glibc LC_* categories; it does not export a
persistent LC_ALL override, change the environment of existing sessions,
or replace personal desktop locale settings. Unspecified categories inherit
LANG when no other environment override is present. Desktop/session launchers
may apply their own user-specific environment after the system defaults.
Regression tests source isolated generated scripts in Bash and, when installed,
C shell and compare the resulting environment with the locale1 property.

## Keyboard validation and conversion

Nonempty console keymap and toggle names must identify installed readable
`.map` or `.map.gz` files under `/usr/share/keymaps`, `/usr/share/kbd/keymaps`
or `/usr/lib/kbd/keymaps`. The daemon searches subdirectories and supports
file aliases but does not follow symlink directories. Invalid requests fail
before Polkit and are checked again after authorization. Empty values retain
reset semantics. This verifies file availability, not map contents; no
keymap is loaded during validation.

X11 requests are syntax-checked and compiled against installed XKB rules
with libxkbcommon before Polkit authorization and again before writing.
Compilation does not contact a display server or inherit XKB_DEFAULT_*
names. Failed compilation rejects the request; unavailable derived X11
mappings are skipped. Like upstream, this tests compilability, not whether
every model or option is independently recognized by the rules. Unlike
upstream's optional runtime loader, libxkbcommon is a required dependency.


`SetVConsoleKeyboard` and `SetX11Keyboard` both accept a `convert`
boolean. When `true`, the daemon uses the systemd v262
`kbd-model-map` table (installed under `${datadir}/localed/`) and
upstream-style weighted matching for layout, model, variant and options.
It prefers installed XKB-derived maps under the standard keymap roots'
`xkb/` subdirectories and supports legacy maps, including the Slackware
`ch-fr` and `ch` aliases. Console-to-X11 conversion takes all four XKB
fields from the table and validates the result with libxkbcommon.
Uninstalled console maps cannot win a conversion. If no usable mapping
exists or the requested side is reset, the other side is left unchanged;
the requested configuration is still written. This best-effort policy
differs from upstream clearing the other side on an empty conversion.
The table is read from the configured package data path, not from a
caller-controlled environment variable. Actual keymap files remain
owned by the kbd package.

### Runtime console keymap application

After an authorized console update (including an X11 conversion) commits
successfully, localed attempts to load the new primary and optional toggle
map using `/usr/bin/loadkeys -q -C /dev/tty0` and `-u` in Unicode console
mode. This is a direct invocation with a restricted environment, not a
shell or a systemd service. The daemon skips unchanged maps, empty primary
maps, and absent/non-VT consoles. The child is killed and reaped on a
five-second timeout; this wait temporarily blocks the daemon's request
handling without re-entering its main context. Runtime failures are logged,
not returned as failed configuration writes, matching upstream's best-effort
reload policy. No runtime operation is attempted after a failed transaction.
The existing Slackware boot script and toggle sidecar format are unchanged;
the boot script still loads only the primary map. This phase adds live toggle
application, not toggle restoration at boot. For isolated daemon builds,
use `-Dconsole-runtime=false` (default true). Unit and private-bus tests
never invoke the real loadkeys or touch the live console.

## Adding a translation

1. Add the language code to `po/LINGUAS` (one code per line).
2. Generate an initial `.po` file:
   ```sh
   ninja -C build localed-pot
   msginit -l de -o po/de.po -i po/localed.pot
   ```
3. Translate the strings in `po/de.po`.
4. Rebuild; Meson compiles and installs `.mo` files automatically.
