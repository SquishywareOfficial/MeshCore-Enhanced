# Browser flasher tests

From the repository root, using Node.js 22 or newer:

```sh
npm ci --prefix test/flasher
node --test test/flasher/*.test.mjs
```

The test dependencies pin the same esptool-js and SparkMD5 versions imported
by `web/flasher/installer.js`. Update both pins together when upgrading them.
These tests run the real esptool compression and MD5 callback against simulated
USB commands, plus partition-preservation and failure checks. They do not access
connected hardware. Keep dependencies here rather than in `web/flasher`, whose
contents are copied into the public site.
