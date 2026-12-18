package com.tinyheap.mixin;

import com.tinyheap.NativeBridge;
import net.minecraft.world.chunk.ChunkNibbleArray;
import org.spongepowered.asm.mixin.Mixin;
import org.spongepowered.asm.mixin.Shadow;
import org.spongepowered.asm.mixin.Unique;
import org.spongepowered.asm.mixin.injection.At;
import org.spongepowered.asm.mixin.injection.Inject;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfo;
import org.spongepowered.asm.mixin.injection.callback.CallbackInfoReturnable;

import java.lang.ref.Cleaner;

@Mixin(ChunkNibbleArray.class)
public abstract class ChunkNibbleArrayMixin {
    @Shadow
    protected byte[] bytes;

    @Unique
    private volatile long tinyheap$handle;

    @Unique
    private NativeBridge.HandleReleaser tinyheap$releaser;

    @Unique
    private Cleaner.Cleanable tinyheap$cleanable;

    @Inject(method = "<init>([B)V", at = @At("RETURN"))
    private void tinyheap$onConstructFromBytes(byte[] bytes, CallbackInfo ci) {
        this.tinyheap$offload();
    }

    @Inject(method = "clear(I)V", at = @At("HEAD"))
    private void tinyheap$onClear(int defaultValue, CallbackInfo ci) {
        if (this.tinyheap$handle != 0L) {
            this.tinyheap$releaseOffloaded();
        }
    }

    @Inject(method = "get(I)I", at = @At("HEAD"))
    private void tinyheap$beforeGet(int index, CallbackInfoReturnable<Integer> cir) {
        if (this.bytes == null && this.tinyheap$handle != 0L) {
            this.tinyheap$restore();
        }
    }

    @Inject(method = "set(II)V", at = @At("HEAD"))
    private void tinyheap$beforeSet(int index, int value, CallbackInfo ci) {
        if (this.bytes == null && this.tinyheap$handle != 0L) {
            this.tinyheap$restore();
        }
    }

    @Inject(method = "asByteArray()[B", at = @At("HEAD"))
    private void tinyheap$beforeAsByteArray(CallbackInfoReturnable<byte[]> cir) {
        if (this.bytes == null && this.tinyheap$handle != 0L) {
            this.tinyheap$restore();
        }
    }

    @Inject(method = "copy()Lnet/minecraft/world/chunk/ChunkNibbleArray;", at = @At("HEAD"))
    private void tinyheap$beforeCopy(CallbackInfoReturnable<ChunkNibbleArray> cir) {
        if (this.bytes == null && this.tinyheap$handle != 0L) {
            this.tinyheap$restore();
        }
    }

    @Inject(method = "isUninitialized()Z", at = @At("HEAD"), cancellable = true)
    private void tinyheap$beforeIsUninitialized(CallbackInfoReturnable<Boolean> cir) {
        if (this.tinyheap$handle != 0L) {
            cir.setReturnValue(false);
        }
    }

    @Unique
    private synchronized void tinyheap$offload() {
        if (!NativeBridge.isAvailable()) {
            return;
        }
        byte[] data = this.bytes;
        if (data == null || data.length != NativeBridge.NIBBLE_ARRAY_BYTES || this.tinyheap$handle != 0L) {
            return;
        }

        long handle = NativeBridge.intern(data);
        if (handle != 0L) {
            NativeBridge.HandleReleaser releaser = new NativeBridge.HandleReleaser(handle);
            this.tinyheap$releaser = releaser;
            this.tinyheap$cleanable = NativeBridge.registerCleaner(this, releaser);
            this.tinyheap$handle = handle;
            this.bytes = null;
        }
    }

    @Unique
    private synchronized void tinyheap$restore() {
        long handle = this.tinyheap$handle;
        if (this.bytes != null || handle == 0L) {
            return;
        }

        byte[] restored = NativeBridge.readAndRelease(handle);
        if (restored != null) {
            this.bytes = restored;
        }

        if (this.tinyheap$releaser != null) {
            this.tinyheap$releaser.stealHandle();
            this.tinyheap$releaser = null;
        }
        if (this.tinyheap$cleanable != null) {
            this.tinyheap$cleanable.clean();
            this.tinyheap$cleanable = null;
        }
        this.tinyheap$handle = 0L;
    }

    @Unique
    private synchronized void tinyheap$releaseOffloaded() {
        this.tinyheap$handle = 0L;
        if (this.tinyheap$cleanable != null) {
            this.tinyheap$cleanable.clean();
            this.tinyheap$cleanable = null;
        }
        this.tinyheap$releaser = null;
    }
}