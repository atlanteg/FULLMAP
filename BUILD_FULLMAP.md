# Build FULLMAP

Use Node.js and Python 3 on the build host and the existing upstream
`native/cluster-render/docker/Dockerfile` (Ubuntu 18.04 amd64, gcc 7.5).
Native files target x86-64 MGU. Never run the resulting target binaries against
a vehicle just to test fonts.

From the repository root, build both tool directories with their upstream
`make target` targets. These create and use the pinned local Docker image:

```
make -C native/cluster-render target
make -C native/waze-on-cluster CR=../cluster-render target
node tools/fullmap_pack.js release/out
```

`fullmap_pack.js` takes the completed native builds, creates a build marker,
uses the upstream artifact packer, builds the source-only OAP app and writes
three artifacts plus `catalog.json` and `SHA256SUMS.txt`. The app is marked
`build: unit` and uses the head unit's SDK. No BMW SDK is bundled.

The packer verifies all component versions match. Every file is hashed in the
tool manifest; the catalog hashes the final archives. Run the packer twice
without changes and compare the output checksums before publishing.

For another release change all three component versions and their mutual
minimum dependencies together. Publish the three `.tgz` artifacts in `vX.Y.Z`
and publish the new `catalog.json` in the non-prerelease release named `catalog`.
Upload the versioned packages before changing the catalog. Validate the uploaded
asset digests and fetch the catalog anonymously before announcing it.

Card font pixels are checked by tools/fullmap_preview.cpp. The atlas includes
U+0400..U+045F and U+00B0 from Noto Sans at 28 px in a 32x32 cell, baseline26,
left1, threshold100; advances are the rounded glyph length plus2. The source
font hash and license are recorded in UPSTREAM.md and NotoSans-OFL.txt.

Upstream release workflow examples are retained in release/upstream-workflows;
no GitHub Actions workflow is enabled in this initial public fork.
