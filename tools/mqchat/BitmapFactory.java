package android.graphics;

// Host-test compile shim only. Test identities have no avatar. No Android UI is run.
public final class BitmapFactory {
    public static final class Options { public boolean inJustDecodeBounds; public int outWidth=-1,outHeight=-1; }
    public static Object decodeByteArray(byte[] data,int offset,int length,Options options) { return null; }
}
