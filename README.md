# TinyHeap Native (Minecraft 1.20.1 Fabric)

**TinyHeap** is a lightweight memory-reduction mod for **Minecraft 1.20.1 (Fabric)** engineered specifically for low-RAM and **32-bit Windows** systems (such as Windows 7 32-bit). It moves repetitive 2,048-byte chunk lighting nibble buffers (`ChunkNibbleArray`) out of the Java Virtual Machine (JVM) heap and into compact, deduplicated, reference-counted off-heap C++ memory via JNI, you can also consider this ai slop.

## How It Works
* **Off-Heap C++ Memory Pool:** Intercepts `ChunkNibbleArray` allocations and interns identical 2,048-byte lighting buffers in native C++ memory using FNV-1a hashing and reference counting.
* **Java Heap Relief:** Immediately frees redundant Java `byte[]` arrays once stored off-heap, reducing JVM heap pressure and garbage collection stutters on 1 GB (`-Xmx1024M`) setups.
* **Zero Heavy Dependencies:** Requires only **Fabric Loader** and **Java 17**—no full Fabric API required.
* **Safe Java Fallback:** Automatically detects Windows 32-bit (`x86`) and loads the bundled native DLL; if run on another OS or architecture, it falls back safely to standard vanilla behavior without crashing.

## Requirements
* **Minecraft:** `1.20.1`
* **Mod Loader:** Fabric Loader `>=0.15.0`
* **Java:** Java `17` (32-bit x86 OpenJDK for Windows 7 32-bit)
* **Native Acceleration:** Windows 7 / 8 / 10 (32-bit x86)

## Recommended JVM Arguments (4 GB RAM / 32-Bit Windows)
```text
-Xms512M -Xmx1024M -XX:+UnlockExperimentalVMOptions -XX:+UseG1GC -XX:G1NewSizePercent=20 -XX:G1ReservePercent=20 -XX:MaxGCPauseMillis=50 -XX:G1HeapRegionSize=4M -Dfml.ignoreInvalidMinecraftCertificates=true -Dfml.ignorePatchDiscrepancies=true -Djava.net.preferIPv4Stack=true
```

## Building from Source
This repository uses **GitHub Actions** (`.github/workflows/build.yml`) to cross-compile `src/main/cpp/offheap_memory.cpp` into a static 32-bit Windows DLL (`i686-w64-mingw32-g++`) and package the Fabric `.jar` automatically on every push.

## License
Licensed under the **MIT License**.
