# Explicit guest CONNECT gateway for the LXQt Chrome launcher

The native shell launcher already uses a deliberately configured guest
HTTP gateway. The installed LXQt Chrome launcher now uses the same
credential-free proxy switch only when the kernel has an explicit
gateway configuration. Normal direct networking is unchanged. Do not
override an explicit guest proxy choice, append options after a `--`
separator, or pass the option to renderer and utility processes. No
sandbox, site-isolation or certificate-verification options are changed.

The host unit tests cover valid proxy addresses and rejection of
credentials, whitespace, paths, fragments, invalid ports and short
buffers. The optional isolated guest probe can be built with:

```sh
gcc -nostdlib -fPIE -pie -Wl,--dynamic-linker=/lib64/ld-linux-x86-64.so.2 \
    tools/chrome-gateway-argv-probe.S -o chrome-probe.elf
```

In a **disposable test disk only**, put this probe at
`/opt/google/chrome/chrome`, the real compiled launcher at
`/usr/bin/basicos-chrome-launch`, and include the genuine dynamic ELF
interpreter and an `apps` directory. Run the launcher via the recovery
shell. Without a configured gateway it prints
`CHROME_GATEWAY_ABSENT_OK`; with an explicit test gateway
`-fw_cfg name=opt/basicos/gateway,string=http://10.0.2.2:38163`
and a loopback test clock server it prints `CHROME_GATEWAY_FLAG_OK`.
Both cases were verified in real 1024 MiB BasicOS QEMU guests, exit 0.
This illustrates argument delivery to an isolated probe, not Chrome
network or certificate verification. The actual browser must still
establish and validate its own HTTPS connection.
