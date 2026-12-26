# Getting Vektur Rack onto your iPad

Do steps 1 to 5 once. After that, a new TestFlight build takes one button.
A computer is easier than a phone for step 4, because the key arrives as a file.

**Never put the key in the repository, an issue or a chat.** This repository is public. The key goes only into
GitHub's secrets page, which hides it, even from you, once it is saved.

## 1. Apple Developer Program
Join at <https://developer.apple.com/programs/> if you have not. It is a paid yearly membership, and Apple can take a day or
more to approve it. In App Store Connect, accept any agreement that is waiting under **Business**.

## 2. Register two identifiers
<https://developer.apple.com/account> > **Certificates, Identifiers & Profiles** > **Identifiers** > **+** > **App IDs** > **App**.

| Description | Bundle ID (choose *Explicit*) |
| --- | --- |
| Vektur Rack | `com.dreammusictemple.vekturrack` |
| Vektur Rack synth plug-in | `com.dreammusictemple.vekturrack.synth` |

Leave every capability off. To use a different name, change `APP_ID` in `apple/project.yml` **before** step 3:
it cannot be changed after the app exists. The second identifier must always be the first one plus `.synth`.

## 3. Create the app
<https://appstoreconnect.apple.com> > **Apps** > **+** > **New App**

- Platform: iOS
- Name: Vektur Rack (must be unused on the App Store)
- Bundle ID: `com.dreammusictemple.vekturrack`
- SKU: anything private, such as `vektur-rack`

## 4. Create the upload key
App Store Connect > **Users and Access** > **Integrations** > **App Store Connect API** > **Team Keys** > **+**

- Name: GitHub TestFlight
- Access: **Admin**. Apple only lets Admin keys create the signing certificate for you.
- Download the `.p8` file. Apple lets you download it **once**, so keep a safe private copy.
- Note the **Key ID** beside the key and the **Issuer ID** above the list.

Your **Team ID** (ten characters) is at <https://developer.apple.com/account> under **Membership details**.

An Admin key can manage your whole developer account. If it ever leaks, press **Revoke** beside it on the same page.

## 5. Add four secrets to GitHub
Repository > **Settings** > **Secrets and variables** > **Actions** > **New repository secret**

| Name | Value |
| --- | --- |
| `APPLE_TEAM_ID` | the ten-character Team ID |
| `ASC_KEY_ID` | the Key ID |
| `ASC_ISSUER_ID` | the Issuer ID |
| `ASC_PRIVATE_KEY` | everything in the `.p8` file, including the BEGIN and END lines |

Turn on two-factor sign-in for your GitHub account too: whoever controls the account can use these secrets.

## 6. Send a build
Repository > **Actions** > **TestFlight** > **Run workflow**. When it finishes, Apple processes the build, and it then
appears under **TestFlight** in App Store Connect. Add yourself to an internal testing group, install Apple's
TestFlight app on the iPad, and the build is there.

If a step fails, its summary page shows the reason in red.

## What is automatic
- Every push is compiled and tested on Linux and Mac, and the app and plug-in are tested in an iPad simulator.
- Each upload gets its own build number. The version shown to people is `MARKETING_VERSION` in `apple/project.yml`.
