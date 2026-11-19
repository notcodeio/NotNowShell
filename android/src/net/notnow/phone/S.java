package net.notnow.phone;

import java.util.Locale;

/** Two languages without resource files: the phone's language when it is Russian, English otherwise. */
final class S {
    static final boolean RU = "ru".equals(Locale.getDefault().getLanguage());
    static String t(String en, String ru) { return RU ? ru : en; }
    private S() {}
}
