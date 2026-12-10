Before building the Flatpak, you must build the patches on the root directory first. **The LLVM Extension for freedesktop does not include the MIPS compiler and will fail to build the patches inside the flatpak**.
```sh
make -C patches CC=clang LD=ld.lld
```

Build
```sh
flatpak-builder --force-clean --user --install-deps-from=flathub --repo=repo --install builddir io.github.ewj3drecomp.ewj3drecompiled.json
```

Bundle
```sh
flatpak build-bundle repo io.github.ewj3drecomp.ewj3drecompiled.flatpak io.github.ewj3drecomp.ewj3drecompiled --runtime-repo=https://flathub.org/repo/flathub.flatpakrepo
```

