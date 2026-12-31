package org.libsdl.app;

import android.content.Context;
import android.text.InputType;
import android.view.View;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;
import android.widget.RelativeLayout;

/* SDL's hidden field, told what kind of field it types for (plat.h KB_*: text, search, e-mail, name, secret), so the
   input method shows an @ for an e-mail, keeps a password out of its suggestions and names its action key. In SDL's
   package: its DummyEdit, and where SDL keeps it, are not public. */
public class SbEdit extends DummyEdit {
    static volatile int kind;   // the field now (KB_*)
    int given = -1;             // the kind the input method was last told

    SbEdit(Context c) { super(c); }

    @Override public InputConnection onCreateInputConnection(EditorInfo a) {
        InputConnection ic = super.onCreateInputConnection(a);
        int k = kind; given = k;
        switch (k) {   // one line, so the action key is shown instead of a new line (it still comes to SDL as Enter)
            case 1: a.inputType = InputType.TYPE_CLASS_TEXT; a.imeOptions |= EditorInfo.IME_ACTION_SEARCH; break;
            case 2: a.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_EMAIL_ADDRESS; a.imeOptions |= EditorInfo.IME_ACTION_NEXT; break;
            case 3: a.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_WORDS; a.imeOptions |= EditorInfo.IME_ACTION_DONE; break;
            case 4: a.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD;
                    a.imeOptions |= EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING; break;
            default: break;   // plain text: SDL's own
        }
        return ic;
    }

    /* (the UI thread, after SDL's onCreate) SDL's field is this one: made before SDL's first keyboard would make its own,
       left out of the layout's way until then */
    public static void install(Context c) {
        if (SDLActivity.mTextEdit != null || SDLActivity.mLayout == null) return;
        SbEdit e = new SbEdit(c);
        e.setVisibility(View.GONE);
        SDLActivity.mLayout.addView(e, new RelativeLayout.LayoutParams(0, 0));
        SDLActivity.mTextEdit = e;
    }

    static final int EMPTIED = 100;   // KB_EMPTIED: the app emptied the field typed in, its kind is the same

    /* (the UI thread) the next field's kind; an input method already serving the field for another kind starts again, as
       it does for an emptied one: its word there would go on */
    public static void setKind(Context c, int k) {
        if (k != EMPTIED) kind = k;
        DummyEdit d = SDLActivity.mTextEdit;
        if (!(d instanceof SbEdit) || ((SbEdit) d).given < 0 || ((SbEdit) d).given == k) return;
        InputMethodManager imm = (InputMethodManager) c.getSystemService(Context.INPUT_METHOD_SERVICE);
        if (imm != null) imm.restartInput(d);
    }
}
