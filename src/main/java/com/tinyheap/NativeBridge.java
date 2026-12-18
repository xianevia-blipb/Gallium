package com.tinyheap;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.InputStream;
import java.lang.ref.Cleaner;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.Locale;

public final class NativeBridge {
    public static final int NIBBLE_ARRAY_BYTES = 2048;

    private static final Logger LOGGER = LoggerFactory.getLogger("tinyheap");
    private static final String RESOURCE_PATH = "/natives/windows-x86/tinyheap.dll";
    private static final Cleaner CLEANER = Cleaner.create();

    private static volatile boolean initialized = false;
    private static volatile boolean available = false;

    private NativeBridge() {
    }

    public static synchronized void init() {
        if (initialized) {
            return;
        }
        initialized = true;

        try {
            if (!isWindows32BitX86()) {
                LOGGER.info("[TinyHeap] Non-32-bit-x86-Windows platform detected; using safe Java fallback.");
                return;
            }

            Path tempDll;
            try (InputStream in = NativeBridge.class.getResourceAsStream(RESOURCE_PATH)) {
                if (in == null) {
                    LOGGER.warn("[TinyHeap] Native library {} missing from JAR; using safe Java fallback.", RESOURCE_PATH);
                    return;
                }
                tempDll = Files.createTempFile("tinyheap-", ".dll");
                tempDll.toFile().deleteOnExit();
                Files.copy(in, tempDll, StandardCopyOption.REPLACE_EXISTING);
            }

            System.load(tempDll.toAbsolutePath().toString());
            available = true;
            LOGGER.info("[TinyHeap] Loaded native off-heap memory library from {}", tempDll.getFileName());
        } catch (Throwable t) {
            available = false;
            LOGGER.warn("[TinyHeap] Failed to load native library; using safe Java fallback.", t);
        }
    }

    public static boolean isAvailable() {
        return available;
    }

    public static long intern(byte[] bytes) {
        if (!available || bytes == null || bytes.length != NIBBLE_ARRAY_BYTES) {
            return 0L;
        }
        try {
            return nativeIntern(bytes);
        } catch (Throwable t) {
            available = false;
            LOGGER.error("[TinyHeap] Native intern failed; disabling native offload.", t);
            return 0L;
        }
    }

    public static byte[] readAndRelease(long handle) {
        if (!available || handle == 0L) {
            return null;
        }
        try {
            byte[] out = new byte[NIBBLE_ARRAY_BYTES];
            if (nativeReadAndRelease(handle, out)) {
                return out;
            }
            return null;
        } catch (Throwable t) {
            LOGGER.error("[TinyHeap] Native readAndRelease failed for handle {}.", handle, t);
            return null;
        }
    }

    public static void release(long handle) {
        if (!available || handle == 0L) {
            return;
        }
        try {
            nativeRelease(handle);
        } catch (Throwable t) {
            LOGGER.error("[TinyHeap] Native release failed for handle {}.", handle, t);
        }
    }

    public static Cleaner.Cleanable registerCleaner(Object owner, HandleReleaser releaser) {
        return CLEANER.register(owner, releaser);
    }

    private static boolean isWindows32BitX86() {
        String osName = System.getProperty("os.name", "").toLowerCase(Locale.ROOT);
        String osArch = System.getProperty("os.arch", "").toLowerCase(Locale.ROOT);
        String dataModel = System.getProperty("sun.arch.data.model", "");

        boolean isWindows = osName.contains("win");
        boolean isX86 = "x86".equals(osArch) || "i386".equals(osArch) || "i686".equals(osArch);
        return isWindows && isX86 && !"64".equals(dataModel);
    }

    public static final class HandleReleaser implements Runnable {
        private long handle;

        public HandleReleaser(long handle) {
            this.handle = handle;
        }

        public long stealHandle() {
            long h = this.handle;
            this.handle = 0L;
            return h;
        }

        @Override
        public void run() {
            long h = this.handle;
            if (h != 0L) {
                this.handle = 0L;
                NativeBridge.release(h);
            }
        }
    }

    private static native long nativeIntern(byte[] bytes);

    private static native boolean nativeReadAndRelease(long handle, byte[] dest);

    private static native void nativeRelease(long handle);
}