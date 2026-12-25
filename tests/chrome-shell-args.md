# Chrome shell argument regression

Ordinary BasicOS shell invocation of the installed Chrome executable now
uses graphical Wayland arguments, matching the security-preserving LXQt
launcher, rather than silently inserting a legacy unsandboxed/headless
profile. This shell entry permits only one HTTP(S) URL or about:blank.
A configured HTTP proxy is a distinct validated argument; URL or proxy
whitespace cannot inject flags. The actual sandbox implementation is not
changed by this argument-builder test.

Run `make verify-native` for the host argument regression. For a real
BasicOS shell transport check, build `tests/chrome-shell-argv.S` with
`gcc -nostdlib -static -no-pie` and place it at
`/opt/google/chrome/chrome` only on an isolated disposable test disk.
The stub reports actual argv instead of invoking the browser. Never
overwrite an installed Chrome binary or use the stub in a release.

In the recovery shell, run:

    run /opt/google/chrome/chrome https://example.com
    run /opt/google/chrome/chrome
    run /opt/google/chrome/chrome https://example.com --no-sandbox

The first two must report Wayland, site isolation, the expected URL
and `BASICOS_ARGV_TEST_STUB_OK`, with no sandbox-disabling or headless
flags. The injection case must be rejected before invoking the stub.
The real browser GUI and sandbox behavior require separate tests.
