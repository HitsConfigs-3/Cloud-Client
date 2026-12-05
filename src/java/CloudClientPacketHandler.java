// Netty packet tap for Cloud Client.
//
// This is a behavioural clone of SlinkyFX's dev.slinky.client.packet.PacketPipeline
// (see docs/packet-engine.md). It is defined at runtime by JNI_Bridge.cpp from the
// bytes embedded in CloudClientPacketHandler_bytes.h, so it is never shipped as a
// separate jar and cannot collide with a real Slinky install.
//
// Verdicts returned by the native classify():
//   0 = pass through when the queue is empty, otherwise queue it
//   1 = hold (queue)
//   2 = discard (release the message)
//   3 = send now, bypassing the queue
//
// The native side fails open (returns 0) if anything is wrong.

import io.netty.channel.ChannelDuplexHandler;
import io.netty.channel.ChannelHandlerContext;
import io.netty.channel.ChannelPromise;
import io.netty.util.ReferenceCountUtil;
import io.netty.util.concurrent.ScheduledFuture;

import java.nio.channels.ClosedChannelException;
import java.util.ArrayDeque;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

public final class CloudClientPacketHandler extends ChannelDuplexHandler implements Runnable {
    public static final String NAME = "cloudclient_packets";

    private static final AtomicInteger COUNTER = new AtomicInteger();

    private final ArrayDeque<Entry> inbound = new ArrayDeque<Entry>();
    private final ArrayDeque<Entry> outbound = new ArrayDeque<Entry>();

    private ScheduledFuture<?> polling;
    private ChannelHandlerContext owner;

    private static native int classify(Object packet, boolean outbound, long ageMillis, int sequence);

    public CloudClientPacketHandler() {
    }

    @Override
    public void handlerAdded(ChannelHandlerContext ctx) throws Exception {
        owner = ctx;
        polling = ctx.executor().scheduleWithFixedDelay(this, 4L, 4L, TimeUnit.MILLISECONDS);
    }

    @Override
    public void write(ChannelHandlerContext ctx, Object msg, ChannelPromise promise) throws Exception {
        accept(ctx, msg, promise, true);
    }

    @Override
    public void channelRead(ChannelHandlerContext ctx, Object msg) throws Exception {
        accept(ctx, msg, null, false);
    }

    private void accept(ChannelHandlerContext ctx, Object msg, ChannelPromise promise, boolean outbound) {
        int sequence = COUNTER.getAndIncrement();
        int verdict;
        try {
            verdict = classify(msg, outbound, 0L, sequence);
        } catch (Throwable t) {
            verdict = 0;
        }

        if (verdict == 2) {
            ReferenceCountUtil.release(msg);
            return;
        }

        ArrayDeque<Entry> queue = outbound ? this.outbound : this.inbound;
        if ((verdict == 0 && queue.isEmpty()) || verdict == 3) {
            if (outbound) {
                ctx.write(msg, promise);
            } else {
                ctx.fireChannelRead(msg);
            }
            return;
        }

        queue.add(new Entry(ctx, msg, promise, System.currentTimeMillis(), sequence));
    }

    @Override
    public void run() {
        long now = System.currentTimeMillis();
        poll(inbound, false, now);
        poll(outbound, true, now);
    }

    private void poll(ArrayDeque<Entry> queue, boolean outbound, long now) {
        ChannelHandlerContext flushed = null;
        while (!queue.isEmpty()) {
            Entry entry = queue.peek();
            int verdict;
            try {
                verdict = classify(entry.packet, outbound, now - entry.added, entry.sequence);
            } catch (Throwable t) {
                verdict = 0;
            }

            if (verdict == 1) {
                break;
            }
            if (verdict == 2) {
                queue.removeFirst();
                ReferenceCountUtil.release(entry.packet);
                return;
            }

            if (outbound) {
                entry.context.write(entry.packet, entry.promise);
                flushed = entry.context;
            } else {
                entry.context.fireChannelRead(entry.packet);
            }
            queue.removeFirst();
        }
        if (flushed != null) {
            flushed.flush();
        }
    }

    @Override
    public void handlerRemoved(ChannelHandlerContext ctx) throws Exception {
        cancel();
        drain(ctx, inbound, false);
        drain(ctx, outbound, true);
        ctx.flush();
        owner = null;
    }

    @Override
    public void channelInactive(ChannelHandlerContext ctx) throws Exception {
        cancel();
        drain(ctx, inbound, false);
        drain(ctx, outbound, true);
        super.channelInactive(ctx);
    }

    private void cancel() {
        if (polling != null) {
            polling.cancel(false);
            polling = null;
        }
    }

    private void drain(ChannelHandlerContext ctx, ArrayDeque<Entry> queue, boolean outbound) {
        while (!queue.isEmpty()) {
            Entry entry = queue.removeFirst();
            if (!ctx.channel().isOpen()) {
                ReferenceCountUtil.release(entry.packet);
                if (entry.promise != null) {
                    entry.promise.tryFailure(new ClosedChannelException());
                }
            } else if (outbound) {
                ctx.write(entry.packet, entry.promise);
            } else {
                ctx.fireChannelRead(entry.packet);
            }
        }
    }

    private static final class Entry {
        final ChannelHandlerContext context;
        final Object packet;
        final ChannelPromise promise;
        final long added;
        final int sequence;

        Entry(ChannelHandlerContext context, Object packet, ChannelPromise promise, long added, int sequence) {
            this.context = context;
            this.packet = packet;
            this.promise = promise;
            this.added = added;
            this.sequence = sequence;
        }
    }
}
