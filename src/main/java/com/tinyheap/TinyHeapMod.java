package com.tinyheap;

import net.fabricmc.api.ModInitializer;

public final class TinyHeapMod implements ModInitializer {
    @Override
    public void onInitialize() {
        NativeBridge.init();
    }
}