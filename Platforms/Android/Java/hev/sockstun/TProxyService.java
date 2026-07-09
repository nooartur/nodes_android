package hev.sockstun;

/**
 * JNI registration shim required by the upstream Android build of
 * libhev-socks5-tunnel. The 2p2 node calls the exported C API directly.
 */
public final class TProxyService {
    private native void TProxyStartService(String configPath, int tunFd);
    private native void TProxyStopService();
    private native long[] TProxyGetStats();
}
