package com.ps2recomp.android;

import android.content.Context;
import android.content.Intent;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.net.Uri;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.List;

public final class GameMenuExtensions {

    private static final String URL_HIKKI = "https://github.com/datfooldive";
    private static final String URL_POTATO = "https://github.com/PotatoRecomp";
    private static final String URL_DONATE = "https://sociabuzz.com/datfooldive/tribe";

    private static native boolean[] nativeGetCheats();
    private static native void nativeSetCheats(boolean unlimitedHp, boolean unlockAll);

    private static native byte[] nativeListMods();
    private static native void nativeSetMod(byte[] id, boolean enabled, int character);
    private static native String[] nativeCharacterNames();
    private static native void nativeReloadMods();
    private static native void nativeRemoveMod(byte[] id);
    private static native byte[] nativeInstallMod(byte[] path);

    private static byte[] utf8(String s) {
        return s.getBytes(StandardCharsets.UTF_8);
    }

    public static List<SettingsMenu.ExtraTab> createTabs(SettingsMenu menu) {
        return Arrays.asList(new CheatsTab(), new ModsTab((GameActivity) menu.getContext()), new CreditsTab());
    }

    public static View createStartupSplash(GameActivity activity, Runnable onDone) {
        UpdateChecker.checkOnce(activity, info -> showUpdateNotice(activity, info));
        return null;
    }

    private static final class CheatsTab implements SettingsMenu.ExtraTab {
        private boolean unlimitedHp = false;
        private boolean unlockAll = false;

        @Override
        public String getTitle() {
            return "Cheats";
        }

        @Override
        public MenuIcons.Icon getIcon() {
            return MenuIcons.Icon.BOLT;
        }

        @Override
        public void sync() {
            try {
                boolean[] flags = nativeGetCheats();
                if (flags != null && flags.length >= 2) {
                    unlimitedHp = flags[0];
                    unlockAll = flags[1];
                }
            } catch (Throwable ignored) {}
        }

        @Override
        public void buildContent(SettingsMenu menu) {
            menu.addSectionHeader("Debug Cheats");
            menu.addToggleRow("Unlimited HP (P1)", unlimitedHp, v -> {
                unlimitedHp = v;
                apply();
                menu.rebuildContent();
            });
            menu.addToggleRow("Unlock All", unlockAll, v -> {
                unlockAll = v;
                apply();
                menu.rebuildContent();
            });
        }

        private void apply() {
            try {
                nativeSetCheats(unlimitedHp, unlockAll);
            } catch (Throwable ignored) {}
        }
    }

    private static final class ModsTab implements SettingsMenu.ExtraTab {
        private final GameActivity activity;
        private String status = null;
        private boolean installing = false;

        ModsTab(GameActivity activity) {
            this.activity = activity;
        }

        @Override
        public String getTitle() {
            return "Mods";
        }

        @Override
        public String getTitle(SettingsMenu menu) {
            return menu.str(R.string.tab_mods);
        }

        @Override
        public boolean hostsTextures() {
            return true;
        }

        @Override
        public MenuIcons.Icon getIcon() {
            return MenuIcons.Icon.LAYERS;
        }

        @Override
        public void sync() {}

        @Override
        public void buildContent(SettingsMenu m) {
            LinearLayout box = m.getContentBox();
            LinearLayout top = new LinearLayout(activity);
            top.setGravity(Gravity.CENTER_VERTICAL);
            top.setPadding(0, m.dp(6), 0, m.dp(10));
            addTopButton(m, top, MenuIcons.Icon.DOWNLOAD, R.string.btn_install, true, 106, v -> {
                if (!installing) install(m);
            });
            addTopButton(m, top, MenuIcons.Icon.REFRESH, R.string.btn_reload, false, 112, v -> {
                m.reloadTexturesFromNative();
                nativeReloadMods();
                status = null;
                m.rebuildContent();
            });
            addTopButton(m, top, MenuIcons.Icon.CAMERA, R.string.btn_snapshot, false, 116, v -> m.triggerTextureSnapshot());
            box.addView(top);

            if (status != null && !status.isEmpty()) addNote(m, status);

            String list;
            try {
                list = new String(nativeListMods(), StandardCharsets.UTF_8);
            } catch (Throwable t) {
                return;
            }
            if (list.isEmpty()) addNote(m, m.str(R.string.mods_empty));
            for (String entry : list.split("\\x1e")) {
                String[] f = entry.split("\\x1f", -1);
                if (f.length >= 5) addMod(m, utf8(f[0]), f[1], f[2], f[3], f[4].equals("1"));
            }
            m.addTexturesSection(false);
        }

        private void addTopButton(SettingsMenu m, LinearLayout top, MenuIcons.Icon icon, int label, boolean primary,
                                  int width, View.OnClickListener onClick) {
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(m.dp(width), m.dp(34));
            lp.rightMargin = m.dp(8);
            top.addView(m.makeIconActionButton(icon, m.str(label), primary, onClick), lp);
        }

        private void addNote(SettingsMenu m, String text) {
            TextView note = m.makeText(text, 12, SettingsMenu.TEXT_MUTED, false);
            note.setPadding(0, 0, 0, m.dp(8));
            m.getContentBox().addView(note);
        }

        private void addMod(SettingsMenu m, byte[] id, String name, String info, String target, boolean enabled) {
            LinearLayout row = m.makeCardRow();
            LinearLayout labels = new LinearLayout(activity);
            labels.setOrientation(LinearLayout.VERTICAL);
            labels.addView(m.makeText(name, 13, SettingsMenu.TEXT_PRIMARY, enabled));
            if (!info.isEmpty()) labels.addView(m.makeText(info, 11, SettingsMenu.TEXT_MUTED, false));

            TextView replace = m.makeActionButton(m.str(R.string.mods_replace_target, target), true,
                    v -> pickCharacter(m, id, name, enabled ? target : ""));
            replace.setTextSize(11);
            replace.setPadding(m.dp(8), m.dp(2), m.dp(8), m.dp(2));
            LinearLayout.LayoutParams rp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, m.dp(26));
            rp.topMargin = m.dp(4);
            labels.addView(replace, rp);
            row.addView(labels, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

            LinearLayout.LayoutParams tp = new LinearLayout.LayoutParams(m.dp(56), m.dp(30));
            tp.rightMargin = m.dp(6);
            row.addView(m.makeActionButton(enabled ? "ON" : "OFF", enabled, v -> {
                nativeSetMod(id, !enabled, -1);
                status = null;
                m.rebuildContent();
            }), tp);

            View trash = m.makeIconButton(MenuIcons.Icon.TRASH, true, v ->
                    UiDialog.showMessage(activity, m.str(R.string.mods_remove), name, true, m.str(R.string.mods_picker_cancel), null, m.str(R.string.mods_remove), true, () -> {
                        nativeRemoveMod(id);
                        status = null;
                        m.rebuildContent();
                    }));
            row.addView(trash, new LinearLayout.LayoutParams(m.dp(34), m.dp(30)));
        }

        private void pickCharacter(SettingsMenu m, byte[] id, String name, String current) {
            String[] names = nativeCharacterNames();
            String[] labels = new String[names.length + 1];
            labels[0] = m.str(R.string.mods_picker_none);
            System.arraycopy(names, 0, labels, 1, names.length);
            UiDialog.showSingleChoice(activity, m.str(R.string.mods_picker_title, name), labels,
                    Arrays.asList(names).indexOf(current) + 1, m.str(R.string.mods_picker_cancel), which -> {
                        nativeSetMod(id, which > 0, which - 1);
                        status = null;
                        m.rebuildContent();
                    });
        }

        private void install(SettingsMenu m) {
            activity.pickZipFile(new GameActivity.ZipPickCallback() {
                @Override
                public void onPicked(String tempFilePath) {
                    activity.runOnUiThread(() -> finish(m, true, m.str(R.string.mods_installing)));
                    String message;
                    try {
                        message = new String(nativeInstallMod(utf8(tempFilePath)), StandardCharsets.UTF_8);
                    } catch (Throwable t) {
                        message = "Install failed";
                    }
                    final String result = message;
                    activity.runOnUiThread(() -> finish(m, false, result));
                }

                @Override
                public void onError(String message) {
                    finish(m, false, message);
                }
            });
        }

        private void finish(SettingsMenu m, boolean busy, String message) {
            installing = busy;
            status = message;
            if (m.isOpen()) m.rebuildContent();
        }
    }

    private static final class CreditsTab implements SettingsMenu.ExtraTab {
        @Override
        public String getTitle() {
            return "Credits";
        }

        @Override
        public String getTitle(SettingsMenu menu) {
            return menu.str(R.string.tab_credits);
        }

        @Override
        public MenuIcons.Icon getIcon() {
            return MenuIcons.Icon.HEART;
        }

        @Override
        public void sync() {}

        @Override
        public void buildContent(SettingsMenu menu) {
            menu.addSectionHeader(menu.str(R.string.tab_credits));
            menu.addActionRow("Hikki", "GITHUB", v -> openUrl(menu.getContext(), URL_HIKKI));
            menu.addActionRow("PotatoRecomp", "GITHUB", v -> openUrl(menu.getContext(), URL_POTATO));

            menu.addSectionHeader(menu.str(R.string.sec_support));
            LinearLayout row = menu.makeRow(menu.str(R.string.opt_support_dev));
            row.addView(menu.makeActionButton(menu.str(R.string.btn_donate), true,
                    v -> openUrl(menu.getContext(), URL_DONATE)),
                    new LinearLayout.LayoutParams(menu.dp(104), menu.dp(32)));
        }
    }

    private static void showUpdateNotice(GameActivity activity, UpdateChecker.Info info) {
        ViewGroup content = activity.findViewById(android.R.id.content);
        if (content == null) return;
        final float density = activity.getResources().getDisplayMetrics().density;

        LinearLayout card = new LinearLayout(activity);
        card.setOrientation(LinearLayout.HORIZONTAL);
        card.setGravity(Gravity.CENTER_VERTICAL);
        card.setBackground(box(SettingsMenu.BG_PANEL, SettingsMenu.ACCENT, density));
        card.setPadding(dp(12, density), dp(8, density), dp(10, density), dp(8, density));
        card.setClickable(true);

        LinearLayout texts = new LinearLayout(activity);
        texts.setOrientation(LinearLayout.VERTICAL);
        String title = UiLang.str(activity, R.string.update_available);
        if (!info.versionName.isEmpty()) title += " v" + info.versionName;
        texts.addView(text(activity, title, 12f, SettingsMenu.TEXT_PRIMARY, true));
        String note = UiLang.isIndonesian(activity) && !info.notesId.isEmpty() ? info.notesId : info.notesEn;
        if (!note.isEmpty()) {
            texts.addView(text(activity, note, 11.5f, SettingsMenu.TEXT_MUTED, false));
        }
        LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(
                0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        tlp.rightMargin = dp(10, density);
        card.addView(texts, tlp);

        card.addView(button(activity, density, R.string.update_download, true, v -> {
            content.removeView(card);
            openUrl(activity, info.url);
        }), new LinearLayout.LayoutParams(dp(104, density), dp(30, density)));

        LinearLayout.LayoutParams llp = new LinearLayout.LayoutParams(dp(68, density), dp(30, density));
        llp.leftMargin = dp(6, density);
        card.addView(button(activity, density, R.string.update_later, false,
                v -> content.removeView(card)), llp);

        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                dp(460, density), ViewGroup.LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        lp.topMargin = dp(12, density);
        content.addView(card, lp);
    }

    private static int dp(int value, float density) {
        return Math.round(value * density);
    }

    private static TextView button(GameActivity activity, float density, int label,
                                   boolean primary, View.OnClickListener onClick) {
        TextView btn = text(activity, UiLang.str(activity, label), 12f, SettingsMenu.TEXT_PRIMARY, true);
        btn.setGravity(Gravity.CENTER);
        btn.setIncludeFontPadding(false);
        StateListDrawable bg = new StateListDrawable();
        bg.addState(new int[]{android.R.attr.state_pressed},
                box(SettingsMenu.BTN_PRESSED, 0x55FFFFFF, density));
        bg.addState(new int[0], box(primary ? SettingsMenu.ACCENT : 0xB8121722,
                primary ? SettingsMenu.ACCENT : 0x38FFFFFF, density));
        btn.setBackground(bg);
        btn.setOnClickListener(onClick);
        return btn;
    }

    private static GradientDrawable box(int fill, int border, float density) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(fill);
        d.setStroke(Math.max(1, Math.round(density)), border);
        return d;
    }

    private static TextView text(GameActivity activity, String value, float sp, int color, boolean bold) {
        TextView t = new TextView(activity);
        t.setText(value);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        if (bold) t.setTypeface(Typeface.DEFAULT_BOLD);
        return t;
    }

    private static void openUrl(Context context, String url) {
        try {
            context.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
        } catch (Throwable ignored) {}
    }
}
