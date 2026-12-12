#!/usr/bin/env python3
"""Exercise an installer prompt in isolation, using a PTY and a fake browser."""

import errno
import os
from pathlib import Path
import pty
import re
import select
import shutil
import subprocess
import sys
import termios
import time
import unittest


URL = "https://github.com/KROU4/PS5CameraDriver"


def isolated_programs(installer):
    source = installer.read_text(encoding="utf-8")
    locale = re.search(r'^case ".*LC_ALL.* esac$', source, re.MULTILINE)
    translate = re.search(r"^t\(\) \{.*\}$", source, re.MULTILINE)
    parse_args = re.search(r"^bokeh=ask\n.*?^done$", source, re.MULTILINE | re.DOTALL)
    offer = re.search(r"^offer_github_star\(\) \{\n.*?^\}", source, re.MULTILINE | re.DOTALL)
    opener = re.search(r"^open_github_repository\(\) \{\n.*?^\}", source, re.MULTILINE | re.DOTALL)
    if not all((locale, translate, parse_args, offer, opener)):
        raise AssertionError(f"Unable to isolate the GitHub prompt from {installer}")
    if source.rstrip().splitlines()[-1].strip() != "offer_github_star":
        raise AssertionError(f"Expected a GitHub offer at successful completion in {installer}")
    prompt = "\n".join((
        "set -euo pipefail",
        locale[0],
        translate[0],
        offer[0],
        parse_args[0],
        'open_github_repository() { printf "OPEN %s\\n" "$1"; return "$browser_status"; }',
        "offer_github_star",
        # A browser failure must not terminate the installer with errexit enabled.
        "wait",
        "echo INSTALL_COMPLETE",
    ))
    # Record the launch boundary on fd 3 because the installer silences the browser.
    # Both commands are fakes, including the absolute command used on macOS.
    desktop = "\n".join((
        "set -euo pipefail",
        "exec 3>&1",
        'sudo() { printf "SUDO %s\\n" "$*" >&3; }',
        'function /bin/launchctl { printf "LAUNCHCTL %s\\n" "$*" >&3; }',
        'function /usr/bin/sudo { printf "DIRECT SUDO %s\\n" "$*" >&3; }',
        'function /usr/bin/open { printf "DIRECT OPEN %s\\n" "$*" >&3; }',
        'function /usr/bin/xdg-open { printf "DIRECT XDG-OPEN %s\\n" "$*" >&3; }',
        opener[0],
        'open_github_repository "$1"',
        "wait",
    ))
    return prompt, desktop


def run_prompt(program, answer, *, args=(), russian=False, tty="both", browser_status=0, extra_env=None):
    command = [shutil.which("bash"), "-c", program, "test-install-star", *args]
    env = {
        "LANG": "ru_RU.UTF-8" if russian else "C",
        "browser_status": str(browser_status),
        "PATH": "",
    }
    if extra_env:
        env.update(extra_env)
    if not tty:
        completed = subprocess.run(command, env=env, input=answer, capture_output=True, timeout=5)
        return completed.returncode, (completed.stdout + completed.stderr).decode("utf-8")

    output = bytearray()
    master, slave = pty.openpty()
    try:
        attrs = termios.tcgetattr(slave)
        attrs[3] &= ~termios.ECHO
        termios.tcsetattr(slave, termios.TCSANOW, attrs)
        input_tty = tty in ("both", "stdin")
        output_tty = tty in ("both", "stdout")
        with subprocess.Popen(
            command, env=env,
            stdin=slave if input_tty else subprocess.DEVNULL,
            stdout=slave if output_tty else subprocess.PIPE,
            stderr=subprocess.STDOUT,
        ) as child:
            try:
                if input_tty:
                    os.write(master, answer)
                os.close(slave)
                slave = None
                if not output_tty:
                    stdout, _ = child.communicate(timeout=5)
                    return child.returncode, stdout.decode("utf-8")
                deadline = time.monotonic() + 5
                while True:
                    remaining = deadline - time.monotonic()
                    if remaining <= 0 or not select.select([master], [], [], remaining)[0]:
                        raise TimeoutError("GitHub prompt did not finish")
                    try:
                        chunk = os.read(master, 8192)
                    except OSError as error:
                        if error.errno != errno.EIO:
                            raise
                        break
                    if not chunk:
                        break
                    output.extend(chunk)
                return child.wait(timeout=5), output.decode("utf-8")
            finally:
                if child.poll() is None:
                    child.kill()
    finally:
        os.close(master)
        if slave is not None:
            os.close(slave)


class GitHubStarTests(unittest.TestCase):
    def exercise(self, answer, *, prompt=r"\bstar\b", opens=False, **options):
        status, output = run_prompt(self.program, answer, **options)
        self.assertEqual(status, 0, output)
        self.assertIn("INSTALL_COMPLETE", output)
        opens_logged = re.findall(r"^OPEN (.*)$", output.replace("\r", ""), re.MULTILINE)
        self.assertEqual(opens_logged, [URL] if opens else [], output)
        if prompt:
            self.assertRegex(output, prompt)
            self.assertIn("GitHub", output)
        else:
            self.assertNotIn("GitHub", output)

    def test_explicit_english_consent_opens_the_repository(self):
        self.exercise(b"y\n", opens=True)

    def test_explicit_russian_consent_opens_the_repository(self):
        self.exercise("д\n".encode(), opens=True, russian=True, prompt="зв[её]зд")

    def test_refusal_leaves_the_browser_closed(self):
        self.exercise(b"n\n")

    def test_enter_leaves_the_browser_closed(self):
        self.exercise(b"\n")

    def test_eof_leaves_the_browser_closed(self):
        self.exercise(b"\x04")

    def test_unrecognized_input_leaves_the_browser_closed(self):
        self.exercise(b"yesterday\n")

    def test_browser_failure_preserves_successful_completion(self):
        self.exercise(b"y\n", opens=True, browser_status=1)

    def test_bokeh_mode_skips_the_offer_even_with_a_tty(self):
        self.exercise(b"y\n", args=("--bokeh", "off"), prompt=None)

    def test_redirected_input_skips_the_offer(self):
        self.exercise(b"", tty="stdout", prompt=None)

    def test_redirected_output_skips_the_offer(self):
        self.exercise(b"y\n", tty="stdin", prompt=None)

    def test_root_without_a_user_session_never_invokes_an_opener(self):
        for sudo_uid in ("", "0"):
            with self.subTest(sudo_uid=sudo_uid):
                status, output = run_prompt(
                    self.desktop, b"", args=(URL,), tty=None,
                    extra_env={"SUDO_UID": sudo_uid, "DISPLAY": ":1"},
                )
                self.assertEqual(status, 0, output)
                self.assertEqual(output, "")

    def test_desktop_launch_drops_to_the_invoking_user(self):
        status, output = run_prompt(
            self.desktop, b"", args=(URL,), tty=None,
            extra_env={"SUDO_UID": "1000", "DISPLAY": ":1"},
        )
        self.assertEqual(status, 0, output)
        if "LAUNCHCTL" in output:
            self.assertIn("LAUNCHCTL asuser 1000 /usr/bin/sudo -n -H -u #1000 -- /usr/bin/open", output)
        else:
            self.assertIn("SUDO -n -H -u #1000 -- env ", output)
            self.assertIn("xdg-open ", output)
        self.assertIn(URL, output)


if __name__ == "__main__":
    GitHubStarTests.program, GitHubStarTests.desktop = isolated_programs(Path(sys.argv.pop(1)))
    unittest.main(verbosity=2)
