package com.qtscrcpy;

import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.drawable.Drawable;
import android.os.Looper;
import android.os.UserHandle;
import android.util.Base64;
import org.json.JSONArray;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.lang.reflect.Constructor;
import java.util.LinkedHashMap;
import java.util.Map;

/** Read-only app/package catalog, run as adb shell via app_process; no APK installation. */
public final class AppCatalog {
    private static Context contextForUser(int userId) throws Exception {
        Looper.prepareMainLooper();
        Class<?> activityThread = Class.forName("android.app.ActivityThread");
        Object thread = activityThread.getMethod("systemMain").invoke(null);
        Context system = (Context) activityThread.getMethod("getSystemContext").invoke(thread);
        Constructor<UserHandle> constructor = UserHandle.class.getDeclaredConstructor(int.class);
        UserHandle user = constructor.newInstance(userId);
        Context scoped = (Context) Context.class.getMethod("createPackageContextAsUser",
                String.class, int.class, UserHandle.class).invoke(system, "android", 0, user);
        int actual = (Integer) Context.class.getMethod("getUserId").invoke(scoped);
        if (actual != userId) {
            throw new IllegalStateException("Android user context mismatch");
        }
        return scoped;
    }

    private static String icon(ResolveInfo resolve, ApplicationInfo application, PackageManager pm) {
        Bitmap bitmap = null;
        try {
            Drawable drawable = resolve != null ? resolve.loadIcon(pm) : application.loadIcon(pm);
            if (drawable == null) {
                return "";
            }
            bitmap = Bitmap.createBitmap(96, 96, Bitmap.Config.ARGB_8888);
            drawable.setBounds(0, 0, 96, 96);
            drawable.draw(new Canvas(bitmap));
            ByteArrayOutputStream bytes = new ByteArrayOutputStream();
            if (!bitmap.compress(Bitmap.CompressFormat.PNG, 100, bytes)) {
                return "";
            }
            return Base64.encodeToString(bytes.toByteArray(), Base64.NO_WRAP);
        } catch (RuntimeException ignored) {
            // One bad resource must not prevent other packages from being shown.
            return "";
        } finally {
            if (bitmap != null) {
                bitmap.recycle();
            }
        }
    }

    private static void collect(PackageManager pm, String category,
                                Map<String, JSONObject> apps) throws Exception {
        Intent intent = new Intent(Intent.ACTION_MAIN).addCategory(category);
        for (ResolveInfo resolve : pm.queryIntentActivities(intent, 0)) {
            ActivityInfo activity = resolve.activityInfo;
            if (activity == null || activity.applicationInfo == null || !activity.exported || !activity.enabled
                    || !activity.applicationInfo.enabled) {
                continue;
            }
            // Keep the best phone launcher; add TV-only apps in the second pass.
            if (apps.containsKey(activity.packageName)) {
                if (Intent.CATEGORY_LEANBACK_LAUNCHER.equals(category)) {
                    apps.get(activity.packageName).put("tv", true);
                }
                continue;
            }
            JSONObject app = new JSONObject();
            app.put("package", activity.packageName);
            app.put("enabled", activity.applicationInfo.enabled);
            CharSequence label;
            try {
                label = resolve.loadLabel(pm);
            } catch (RuntimeException ignored) {
                label = activity.packageName;
            }
            app.put("label", label == null ? activity.packageName : label.toString());
            app.put("component", new ComponentName(activity.packageName, activity.name).flattenToShortString());
            app.put("category", category);
            app.put("system", (activity.applicationInfo.flags
                    & (ApplicationInfo.FLAG_SYSTEM | ApplicationInfo.FLAG_UPDATED_SYSTEM_APP)) != 0);
            app.put("tv", Intent.CATEGORY_LEANBACK_LAUNCHER.equals(category));
            app.put("icon", icon(resolve, activity.applicationInfo, pm));
            apps.put(activity.packageName, app);
        }
    }

    private static void collectInstalled(PackageManager pm, Map<String, JSONObject> apps) throws Exception {
        // Include disabled apps, but not packages uninstalled for the scoped Android user.
        for (ApplicationInfo application : pm.getInstalledApplications(PackageManager.MATCH_DISABLED_COMPONENTS)) {
            if (apps.containsKey(application.packageName)) {
                continue;
            }
            JSONObject app = new JSONObject();
            app.put("package", application.packageName);
            app.put("enabled", application.enabled);
            CharSequence label;
            try {
                label = application.loadLabel(pm);
            } catch (RuntimeException ignored) {
                label = application.packageName;
            }
            app.put("label", label == null ? application.packageName : label.toString());
            app.put("component", "");
            app.put("category", "");
            app.put("system", (application.flags
                    & (ApplicationInfo.FLAG_SYSTEM | ApplicationInfo.FLAG_UPDATED_SYSTEM_APP)) != 0);
            app.put("tv", false);
            app.put("icon", icon(null, application, pm));
            apps.put(application.packageName, app);
        }
    }

    public static void main(String[] args) {
        try {
            if (args.length < 1 || args.length > 2 || (args.length == 2 && !"all".equals(args[1]))) {
                throw new IllegalArgumentException("Expected explicit Android user id and optional all scope");
            }
            int userId = Integer.parseInt(args[0]);
            if (userId < 0) {
                throw new IllegalArgumentException("Invalid Android user id");
            }
            PackageManager pm = contextForUser(userId).getPackageManager();
            Map<String, JSONObject> apps = new LinkedHashMap<>();
            collect(pm, Intent.CATEGORY_LAUNCHER, apps);
            collect(pm, Intent.CATEGORY_LEANBACK_LAUNCHER, apps);
            if (args.length == 2) {
                collectInstalled(pm, apps);
            }
            JSONObject result = new JSONObject();
            result.put("version", 2);
            result.put("user", userId);
            result.put("apps", new JSONArray(apps.values()));
            System.out.println(result.toString());
            System.exit(0);
        } catch (Throwable error) {
            error.printStackTrace(System.err);
            System.exit(1);
        }
    }
}
