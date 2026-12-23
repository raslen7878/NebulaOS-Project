/*
 * Decompiled with CFR 0.151.
 * 
 * Could not load the following classes:
 *  com.mojang.serialization.Codec
 *  io.netty.buffer.ByteBuf
 *  net.minecraft.network.codec.ByteBufCodecs
 *  net.minecraft.network.codec.StreamCodec
 *  net.minecraft.util.ByIdMap
 *  net.minecraft.util.ByIdMap$OutOfBoundsStrategy
 *  net.minecraft.util.StringRepresentable
 */
package net.minecraft.world.entity;

import com.mojang.serialization.Codec;
import io.netty.buffer.ByteBuf;
import java.util.function.IntFunction;
import net.minecraft.network.codec.ByteBufCodecs;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.util.ByIdMap;
import net.minecraft.util.StringRepresentable;

public final class Pose
extends Enum<Pose>
implements StringRepresentable {
    public static final /* enum */ Pose STANDING = new Pose(0, "standing");
    public static final /* enum */ Pose FALL_FLYING = new Pose(1, "fall_flying");
    public static final /* enum */ Pose SLEEPING = new Pose(2, "sleeping");
    public static final /* enum */ Pose SWIMMING = new Pose(3, "swimming");
    public static final /* enum */ Pose SPIN_ATTACK = new Pose(4, "spin_attack");
    public static final /* enum */ Pose CROUCHING = new Pose(5, "crouching");
    public static final /* enum */ Pose LONG_JUMPING = new Pose(6, "long_jumping");
    public static final /* enum */ Pose DYING = new Pose(7, "dying");
    public static final /* enum */ Pose CROAKING = new Pose(8, "croaking");
    public static final /* enum */ Pose USING_TONGUE = new Pose(9, "using_tongue");
    public static final /* enum */ Pose SITTING = new Pose(10, "sitting");
    public static final /* enum */ Pose ROARING = new Pose(11, "roaring");
    public static final /* enum */ Pose SNIFFING = new Pose(12, "sniffing");
    public static final /* enum */ Pose EMERGING = new Pose(13, "emerging");
    public static final /* enum */ Pose DIGGING = new Pose(14, "digging");
    public static final /* enum */ Pose SLIDING = new Pose(15, "sliding");
    public static final /* enum */ Pose SHOOTING = new Pose(16, "shooting");
    public static final /* enum */ Pose INHALING = new Pose(17, "inhaling");
    public static final IntFunction<Pose> BY_ID;
    public static final Codec<Pose> CODEC;
    public static final StreamCodec<ByteBuf, Pose> STREAM_CODEC;
    private final int id;
    private final String name;
    private static final /* synthetic */ Pose[] $VALUES;

    public static Pose[] values() {
        return (Pose[])$VALUES.clone();
    }

    public static Pose valueOf(String name) {
        return Enum.valueOf(Pose.class, name);
    }

    private Pose(int id, String name) {
        this.id = id;
        this.name = name;
    }

    public int id() {
        return this.id;
    }

    public String getSerializedName() {
        return this.name;
    }

    private static /* synthetic */ Pose[] $values() {
        return new Pose[]{STANDING, FALL_FLYING, SLEEPING, SWIMMING, SPIN_ATTACK, CROUCHING, LONG_JUMPING, DYING, CROAKING, USING_TONGUE, SITTING, ROARING, SNIFFING, EMERGING, DIGGING, SLIDING, SHOOTING, INHALING};
    }

    static {
        $VALUES = Pose.$values();
        BY_ID = ByIdMap.continuous(Pose::id, (Object[])Pose.values(), (ByIdMap.OutOfBoundsStrategy)ByIdMap.OutOfBoundsStrategy.ZERO);
        CODEC = StringRepresentable.fromEnum(Pose::values);
        STREAM_CODEC = ByteBufCodecs.idMapper(BY_ID, Pose::id);
    }
}
