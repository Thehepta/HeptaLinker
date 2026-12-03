package com.hepta.guardlinker;

import android.util.Log;

import java.io.File;
import java.lang.reflect.Field;
import java.util.ArrayList;
import java.util.List;

import dalvik.system.BaseDexClassLoader;
import dalvik.system.PathClassLoader;
public class linker {


    static {
        System.loadLibrary("guardlinker");
        PathClassLoader loader = (PathClassLoader) linker.class.getClassLoader();
        List<String>  NativeLibraryDir = null;
        try {
            NativeLibraryDir = getNativeLibraryDir(loader);
        } catch (Exception e) {
            throw new RuntimeException(e);
        }
        Log.e("linker",NativeLibraryDir.toString());
    }

    public static List<String>  getNativeLibraryDir(ClassLoader loader) throws Exception {
        if (loader == null) return null;

        // 判断是不是 BaseDexClassLoader
        Class<?> baseCls = Class.forName("dalvik.system.BaseDexClassLoader");
        if (!baseCls.isInstance(loader)) {
            return null;
        }

        // BaseDexClassLoader.pathList
        Field pathListField = baseCls.getDeclaredField("pathList");
        pathListField.setAccessible(true);
        Object pathListObj = pathListField.get(loader);

        // DexPathList.nativeLibraryDirectories
        Class<?> dexPathListCls = Class.forName("dalvik.system.DexPathList");
        Field nativeLibDirsField = dexPathListCls.getDeclaredField("nativeLibraryDirectories");
        nativeLibDirsField.setAccessible(true);

        @SuppressWarnings("unchecked")
        List<File> dirList = (List<File>) nativeLibDirsField.get(pathListObj);
        if (dirList == null || dirList.isEmpty()) {
            return null;
        }
        List<String> strList = new ArrayList<>();
        for (File f : dirList) {
            strList.add(f.getAbsolutePath());
        }

        return strList;
    }

    public static String buildDefaultLibraryPath(String appLibDir) {
        boolean is64 = android.os.Build.SUPPORTED_ABIS[0].contains("64");
        String vendor = is64 ? "/vendor/lib64" : "/vendor/lib";
        String odm = is64 ? "/odm/lib64" : "/odm/lib";
        String system = is64 ? "/system/lib64" : "/system/lib";
        return appLibDir + ":" + vendor + ":" + odm + ":" + system;
    }
    private static native void nativeLoad(String filename, ClassLoader loader);

    public static void loadLibrary(String libname) throws Exception {
//        if(get inst)
        PathClassLoader loader = (PathClassLoader) linker.class.getClassLoader();
        List<String>  NativeLibraryDir = getNativeLibraryDir(loader);
        Log.e("Rzx",NativeLibraryDir.toString());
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
//        String error = nativeLoad(libpath, loader);
//        if (error != null) {
//            throw new UnsatisfiedLinkError(error);
//        }
//        return;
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


