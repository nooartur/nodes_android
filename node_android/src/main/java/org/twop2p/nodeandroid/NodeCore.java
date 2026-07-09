package org.twop2p.nodeandroid;

final class NodeCore {
    static {
        System.loadLibrary("node_android_core");
    }

    private NodeCore() {
    }

    static native boolean setStoragePath(String path);

    static native String snapshotText();
}
