package com.hepta.guardlinker;

import android.util.Log;

import java.io.File;
import java.lang.reflect.Field;
import java.util.ArrayList;
import java.util.List;

import dalvik.system.PathClassLoader;
public class linker {

    static {
        System.loadLibrary("guardlinker");
    }

    private static native String nativeLoad(String filename, ClassLoader loader);

    public static void loadLibrary(String libname) throws Exception {
//        if(get inst)
        PathClassLoader loader = (PathClassLoader) linker.class.getClassLoader();
        String libpath = loader.findLibrary(libname);
        Log.e("Rzx",libpath);
        if (libpath == null){
            libpath = System.mapLibraryName(libname);
        }
        if (libpath == null) {
            // It's not necessarily true that the ClassLoader used
            // System.mapLibraryName, but the default setup does, and it's
            // misleading to say we didn't find "libMyLibrary.so" when we
            // actually searched for "liblibMyLibrary.so.so".
            throw new UnsatisfiedLinkError(loader + " couldn't find \"" +
                    System.mapLibraryName(libpath) + "\"");
        }
        Log.e("Rzx",libpath);
        String error = nativeLoad(libpath, loader);
        if (error != null) {
            throw new UnsatisfiedLinkError(error);
        }
        return;
    }

    public static void load(String filename) {
        PathClassLoader loader = (PathClassLoader) linker.class.getClassLoader();
        if (!(new File(filename).isAbsolute())) {
            throw new UnsatisfiedLinkError(
                    "Expecting an absolute path of the library: " + filename);
        }
        if (filename == null) {
            throw new NullPointerException("filename == null");
        }
        Log.e("Rzx",filename);

//        String error = nativeLoad(filename, loader);
//        if (error != null) {
//            throw new UnsatisfiedLinkError(error);
//        }
    }
}


