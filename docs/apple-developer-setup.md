# Apple Developer setup for an individual

Use this checklist to prepare Hax8, Haxterminal and Haxbrowser for distribution through GitHub Releases and the Hax Suite website. Mac App Store publication is optional.

## 1. Prepare your Apple Account

- [ ] Sign in at [account.apple.com](https://account.apple.com/).
- [ ] Enable two-factor authentication under **Sign-In and Security**.
- [ ] Confirm your legal name, trusted phone number and billing details are current.
- [ ] Have a government-issued photo ID available if Apple requests identity verification.

Individual enrollment uses your legal name as the developer identity. You do not need a company or D-U-N-S number.

## 2. Enroll in the Apple Developer Program

- [ ] Open [Apple Developer enrollment](https://developer.apple.com/programs/enroll/).
- [ ] Sign in and choose **Individual / Sole Proprietor**.
- [ ] Complete identity verification and accept the agreements.
- [ ] Pay the annual membership fee. Apple lists US membership at $99 per year. Confirm the current local price at checkout.
- [ ] Wait for activation and confirm your membership at [Apple Developer Account](https://developer.apple.com/account/).
- [ ] Find your **Team ID** under Membership details and save it for later.

The paid membership provides access to Developer ID signing and notarization. Keep it active for future releases.

## 3. Install Xcode

- [ ] Check available disk space with `df -h /`. Allow room for the download, installation and additional components.
- [ ] Install [Xcode from the Mac App Store](https://apps.apple.com/us/app/xcode/id497799835).
- [ ] Launch Xcode, accept the license and finish installing required components.
- [ ] Open **Xcode → Settings → Accounts** or **Apple Accounts**, add your Apple Account and confirm your paid team appears.
- [ ] Select Xcode under **Settings → Locations → Command Line Tools**.

Verify the tools in Terminal.

```sh
xcode-select -p
xcodebuild -version
xcrun --find notarytool
xcrun --find stapler
```

For the standard installation, the selected developer directory should be `/Applications/Xcode.app/Contents/Developer`. If necessary, select it with `sudo xcode-select --switch /Applications/Xcode.app/Contents/Developer`.

## 4. Create your Developer ID Application certificate

- [ ] In Xcode's account settings, select your paid team and click **Manage Certificates**.
- [ ] Click **+** and choose **Developer ID Application**. Reuse an existing valid identity if you already have its private key on this Mac.
- [ ] Open Keychain Access and check **My Certificates**. Expand the certificate to confirm a private key is attached.
- [ ] Verify the identity in Terminal.

```sh
security find-identity -v -p codesigning
```

Look for `Developer ID Application: Your Legal Name (TEAMID)` among the valid identities. An Apple Development certificate alone will not sign the public ZIP releases correctly. Developer ID Installer is for signed installer packages such as `.pkg` files.

- [ ] If the key is exportable, export the certificate and private key together from Keychain Access as a password-protected `.p12` backup. Store it securely outside the repository and keep the password separately.

See [Apple's Developer ID guidance](https://developer.apple.com/developer-id/).

## 5. Configure notarization credentials

Use an app-specific password for this individual setup.

- [ ] Sign in at [account.apple.com](https://account.apple.com/).
- [ ] Open **Sign-In and Security → App-Specific Passwords**.
- [ ] Generate a password named `Hax Suite Notarization`.
- [ ] In a private Terminal session, run the following interactive command.

```sh
xcrun notarytool store-credentials "HaxSuite-notary"
```

Choose Apple Account authentication. If prompted for an App Store Connect API key path, press Return to skip it. Enter your Apple Account email, Team ID and generated app-specific password when prompted. The command validates the credentials and saves them in Keychain.

- [ ] Confirm authentication works.

```sh
xcrun notarytool history --keychain-profile "HaxSuite-notary"
```

A successful response with an empty submission history is fine. If you change your Apple Account password, you may need to generate a new app-specific password and update the profile.

Keep passwords, private keys, exported identities and recovery codes out of chat, source control and shell command arguments.

## 6. Resume the Hax Suite release

Your personal setup is complete when the membership is active, the Developer ID Application identity is valid and the notarization history command succeeds.

You can then ask the coding agent to continue with this prompt.

> My individual Apple Developer membership is active. The Developer ID Application certificate is in Keychain and the notarization profile is HaxSuite-notary. Continue the MacBook release handoff in docs/macbook-release.md. Prepare and verify the distribution builds locally before publishing.

## Release engineering checklist

The following work can be automated after account setup.

- [ ] Resolve Homebrew and build-account-specific Quartz WebKitGTK runtime paths. Verify dependencies on a clean Mac.
- [ ] Build native arm64 distribution copies and run the regression suite.
- [ ] Configure hardened runtime, secure timestamps and the entitlements required by each executable. Sign nested libraries, helpers and executable code before signing the enclosing apps. Preserve HaxTools as a separate identity.
- [ ] Verify signatures, then submit signed ZIPs to Apple with `xcrun notarytool submit ARCHIVE.zip --keychain-profile "HaxSuite-notary" --wait`.
- [ ] Confirm Apple reports `Accepted`. Inspect the notarization log if a submission fails.
- [ ] Staple each accepted app with `xcrun stapler staple APP.app` and verify with `xcrun stapler validate APP.app`. Rebuild the final distribution ZIPs from the stapled apps.
- [ ] Run `codesign --verify --deep --strict --verbose=2 APP.app` and `spctl --assess --type execute --verbose=4 APP.app` for each app.
- [ ] Test downloaded archives, installation, upgrades and ordinary Finder launches on a clean Mac. Follow the [Finder acceptance checklist](../AGENTS.md#required-finder-acceptance-tests) with Hax8 running.
- [ ] Generate final checksums and follow the [MacBook release handoff](macbook-release.md) for publication, preserving the existing Linux packages.

Replace `ARCHIVE.zip` and `APP.app` with actual paths. The earlier local preview builds use ad-hoc signatures and require additional packaging work before public distribution.

See [Apple's notarization documentation](https://developer.apple.com/documentation/security/notarizing-macos-software-before-distribution).
