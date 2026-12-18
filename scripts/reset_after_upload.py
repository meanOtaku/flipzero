# Boot the app after flashing.
# On this board the RTS reset leaves the C3 in download mode, and a watchdog
# reset run by esptool itself reports a false "Device error" because the chip
# reboots mid-reply. So upload with --after no_reset, then do the watchdog reset
# here and ignore the expected disconnect.
import subprocess
import sys

Import("env")  # noqa: F821  (provided by PlatformIO)


def watchdog_reset(source, target, env):
    port = env.subst("$UPLOAD_PORT")
    esptool = env.subst("$PROJECT_PACKAGES_DIR/tool-esptoolpy/esptool.py")
    cmd = [env.subst("$PYTHONEXE"), esptool, "--chip", "esp32c3", "--port", port,
           "--before", "no_reset", "--after", "watchdog_reset", "--no-stub", "read_mac"]
    result = subprocess.run(cmd, capture_output=True, text=True)
    if "Hard resetting with a watchdog" in result.stdout:
        print("Board reset into the new firmware.")
    else:
        print("Could not reset the board automatically; unplug and replug it.")
        sys.stdout.write(result.stdout[-500:])


env.AddPostAction("upload", watchdog_reset)  # noqa: F821
