# Security policy

## Reporting

Open a private GitHub security advisory on
https://github.com/ruslan-k/fiio-m6-gabagoolOS, or mail the address on the profile.
Please do not open a public issue for a defect that lets someone write to the
device, bypass the production gate, or escape the candidate sandbox.

## What this project ships

- Source code, build scripts and documentation only.
- No FiiO firmware images, no vendor libraries, no rootfs blobs. Anything the
  player needs from the stock firmware is obtained from the user's own device.
- No secrets, tokens or personal data in the repository or in release
  artifacts; release checksums are published next to the artifact.

## Device model

- The player runs inside a candidate sandbox: read-only root and card, a
  session lock, a supervisor that owns the process, and a deploy transaction
  that records the artifact hash.
- The production gate is not bypassable by design. Reports that require
  disabling the gate, SELinux or the capability drop are out of scope: those
  are deliberate safety properties, not bugs.
- The test command channel is a candidate-only diagnostic interface. If you
  find it reachable from a production session or from outside the sandbox,
  that is a security bug: report it.
