# Haxterminal agent instructions

## macOS installation and verification

Use this checklist for future Mac installs and reinstalls. Keep Hax8 running throughout validation so launch conflicts with controlled windows are detectable.

### Setup

- Work from the repository root in a logged-in macOS desktop session.
- Install Xcode Command Line Tools and Homebrew if missing. Install the required libraries with `brew install pkgconf gtk+3 libepoxy libpng json-glib librsvg`. Keep these libraries installed after deployment.
- Preserve the existing browser capability. Browser-enabled builds need the Haxbrowser checkout at `../haxbrowser`, its build dependencies including `libsoup`, and Quartz WebKitGTK 4.1 under `~/.local/opt/webkitgtk-quartz-*`. See `README.md` for overrides. Check these before replacing a browser-enabled installation.
- Inspect `git status --short` and preserve unrelated work and running user sessions.

### Application identities

| Purpose | Bundle | Expected identifier |
| --- | --- | --- |
| Regular Finder launch | `/Applications/Haxterminal.app` | `com.github.kaclark.haxterminal` |
| Controlled `--session` and `--agent` windows | `Contents/Helpers/HaxTools.app` inside Haxterminal | `com.github.kaclark.haxterminal.tools` |
| Media tests | `build/apps.noindex/MediaTest.app` | `com.github.kaclark.haxterminal.media-test` |

Keep development and test bundles under `build/apps.noindex/`. Keep backups outside Spotlight indexing. Avoid registering development copies with Launch Services. The installed regular app must be the only Haxterminal result in Finder.

### Install steps

1. Build the application with `make -j4 app`. Confirm the output is `build/apps.noindex/Haxterminal.app` and includes the expected helper and browser components.
2. Run `make test` and `make test-gui`. The GUI test checks that controlled sessions use HaxTools. For browser-enabled builds, also run `make test-inline` and `make test-metal`. Resolve failures before deployment.
3. Preserve a recoverable copy of the previous installation in an unindexed location. Avoid closing user sessions or terminating Hax8.
4. Run `make install-app` to install the tested bundle into `/Applications/Haxterminal.app`. Use the project install target to retain the nested helper, resources and signatures.
5. Verify the installed bundle against the build. Check the printed identifiers against the table above.

   ```sh
   app=/Applications/Haxterminal.app
   codesign --verify --deep --strict --verbose=2 "$app"
   diff -qr build/apps.noindex/Haxterminal.app "$app"
   plutil -extract CFBundleIdentifier raw "$app/Contents/Info.plist"
   plutil -extract CFBundleIdentifier raw "$app/Contents/Helpers/HaxTools.app/Contents/Info.plist"
   ```

### Required Finder acceptance tests

6. Leave Hax8 running. Confirm its controlled window uses HaxTools. Ensure an old regular Haxterminal process cannot mask the launch test. Protect existing user work before quitting any regular instance.
7. In Finder, open Applications and double-click Haxterminal normally. Do not use `open -n`, session flags, the development executable or a forced new instance. These can bypass the launch conflict being tested.
8. Verify that a visible, focused, independent Haxterminal window appears with a responsive login shell in the user's home directory. Run `pwd` and `ps -p $$ -o pid,ppid,command` in that shell. Confirm the parent belongs to the installed regular app and Hax8 remains separate and operational.
9. Record the shell PID, minimize the regular window with Cmd+M, then double-click Haxterminal in Finder again. Verify the same window returns to the foreground, accepts input and retains its shell PID.
10. Search Finder for Haxterminal applications across This Mac. Confirm the only result is `/Applications/Haxterminal.app`. Cross-check Spotlight and Launch Services with the following commands.

    ```sh
    mdfind 'kMDItemCFBundleIdentifier == "com.github.kaclark.haxterminal"'
    osascript -e 'POSIX path of (path to application id "com.github.kaclark.haxterminal")'
    ```

11. Smoke-test the feature being deployed in the installed regular window. For shell drawer changes, toggle Cmd+J, verify shell persistence and confirm the original pane regains its space and focus.

### Completion and troubleshooting

Report installation success only after the installed bundle, normal Finder launch, independent shell, minimized-window restoration and application resolution checks pass. Record any checks that could not be performed and distinguish installation on disk from verified desktop behavior.

If Finder activates an offscreen tools window or no regular shell appears, inspect running process paths, bundle identifiers and stale application registrations first. This symptom alone does not establish a crash. Preserve active sessions and investigate duplicate development, test or backup registrations before removing anything.
