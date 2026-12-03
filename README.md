# TouchBoost

Raises (or lowers) touch sensitivity for other apps such as games. Needs Shizuku. Android 10 and above.

## How it works
A Shizuku service (shell privileges) creates a virtual touchscreen, takes exclusive control of the
real one, and forwards every touch with each finger's movement scaled relative to where it first
touched down. The game sees a normal touchscreen.

If the service stops or crashes, Android releases the real touchscreen automatically.

## Build the APK with GitHub (no PC needed)
1. Create a free GitHub account and a new repository (name it TouchBoost).
2. Upload everything from this folder to the repository, including the hidden `.github` folder.
   (On the repository page: Add file > Upload files. If `.github` does not upload, use
   Add file > Create new file, type `.github/workflows/build.yml` as the name and paste the
   contents of that file.)
3. Open the Actions tab. The "Build APK" workflow runs by itself. If not, choose it and press Run workflow.
4. When it turns green, open the run and download the artifact `TouchBoost-debug-apk`.
   Unzip it and install the `.apk` on your phone.

If the build is red, open the failed step and send Claude the error text.

## First run on the phone
1. Start Shizuku (wireless debugging on Android 11+, or a computer with adb on Android 10).
2. Open TouchBoost, tap **1. Connect to Shizuku** and allow the permission.
3. Tap **2. Run compatibility check**. It should end with `RESULT: PASS`.
   If it says FAIL, copy the text and send it to Claude.
4. Set the sensitivity slider, tap **Test for 20 seconds**, switch to a game and try your swipes.
   It stops by itself after 20 seconds.
5. If all is well, use **Start** and **Stop**.

Tip: sensitivity scales how far a swipe moves from where the finger landed, so it also affects
scrolling and menus. Turn it off when you leave the game.
