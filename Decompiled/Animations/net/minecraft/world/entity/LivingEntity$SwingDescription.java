/*
 * Decompiled with CFR 0.151.
 * 
 * Could not load the following classes:
 *  net.minecraft.world.InteractionHand
 *  net.minecraft.world.item.component.SwingAnimation
 */
package net.minecraft.world.entity;

import net.minecraft.world.InteractionHand;
import net.minecraft.world.item.component.SwingAnimation;

public record LivingEntity.SwingDescription(InteractionHand hand, SwingAnimation animation, int durationTicks) {
}
