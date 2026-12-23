/*
 * Decompiled with CFR 0.151.
 * 
 * Could not load the following classes:
 *  net.minecraft.util.Mth
 *  net.minecraft.world.InteractionHand
 *  net.minecraft.world.item.component.SwingAnimation
 *  org.jspecify.annotations.Nullable
 */
package net.minecraft.world.entity;

import net.minecraft.util.Mth;
import net.minecraft.world.InteractionHand;
import net.minecraft.world.entity.LivingEntity;
import net.minecraft.world.item.component.SwingAnimation;
import org.jspecify.annotations.Nullable;

public static class LivingEntity.SwingState {
    private  @Nullable LivingEntity.SwingDescription currentSwing;
    private int ticks;
    private float oldAnimation;
    private float animation;

    public boolean startIfAble(InteractionHand hand, SwingAnimation animation, int durationTicks) {
        if (this.currentSwing == null || this.ticks > this.currentSwing.durationTicks / 2 || this.ticks <= 0) {
            this.start(hand, animation, durationTicks);
            return true;
        }
        return false;
    }

    private void start(InteractionHand hand, SwingAnimation animation, int durationTicks) {
        LivingEntity.SwingDescription oldSwing = this.currentSwing;
        this.currentSwing = new LivingEntity.SwingDescription(hand, animation, durationTicks);
        if (!this.currentSwing.equals(oldSwing)) {
            this.oldAnimation = 0.0f;
            this.animation = 0.0f;
        }
        this.ticks = 0;
    }

    public void tick() {
        this.oldAnimation = this.animation;
        if (this.currentSwing != null) {
            if (this.currentSwing.durationTicks > 0) {
                this.animation = Math.min((float)this.ticks / (float)this.currentSwing.durationTicks, 1.0f);
            }
            if (this.ticks++ > this.currentSwing.durationTicks) {
                this.currentSwing = null;
                this.animation = 0.0f;
            }
        } else {
            this.animation = 0.0f;
        }
    }

    public float getAnimation(float partialTicks) {
        if (this.animation >= this.oldAnimation) {
            return Mth.lerp((float)partialTicks, (float)this.oldAnimation, (float)this.animation);
        }
        return Mth.lerp((float)partialTicks, (float)this.oldAnimation, (float)(this.animation + 1.0f));
    }

    public boolean isSwinging() {
        return this.currentSwing != null;
    }
}
