// SPDX-License-Identifier: GPL-3.0-or-later
package org.venture_emu.venture;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Bitmap;
import android.net.Uri;
import android.os.Bundle;
import android.util.Log;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.webkit.CookieManager;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceRequest;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * Meta's sign-in page in a window of Venture's own, for headsets whose browser
 * cannot hand the result back: PICO's presents itself as Quest's browser, so
 * Meta's Continue button opens an address meant for a Quest system app
 * (intent://...;package=com.oculus.vrshell) that the headset does not have.
 *
 * The page is Meta's own, over HTTPS; its host stands above it. Venture reads
 * nothing typed there. It takes only the address the Continue button opens,
 * which a browser would have handed to it.
 */
public final class SignInActivity extends Activity {
    private WebView page;
    private TextView host;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        Uri address = getIntent().getData();
        if (address == null || !"https".equals(address.getScheme())) {
            finish();
            return;
        }
        float unit = getResources().getDisplayMetrics().density;
        LinearLayout window = new LinearLayout(this);
        window.setOrientation(LinearLayout.VERTICAL);
        LinearLayout bar = new LinearLayout(this);
        bar.setGravity(Gravity.CENTER_VERTICAL);
        bar.setBackgroundColor(0xff202124);
        Button back = new Button(this);
        back.setText("\u2190");
        back.setContentDescription(getString(android.R.string.cancel));
        back.setOnClickListener(new View.OnClickListener() {
            @Override public void onClick(View view) { onBackPressed(); }
        });
        host = new TextView(this);
        host.setTextColor(0xffffffff);
        host.setTextSize(18);
        host.setPadding((int) (12 * unit), 0, 0, 0);
        bar.addView(back, new LinearLayout.LayoutParams((int) (72 * unit), (int) (56 * unit)));
        bar.addView(host);
        page = new WebView(this);
        window.addView(bar, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, (int) (56 * unit)));
        window.addView(page, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        setContentView(window);

        WebSettings settings = page.getSettings();
        settings.setJavaScriptEnabled(true);
        settings.setDomStorageEnabled(true);
        settings.setAllowFileAccess(false);
        settings.setAllowContentAccess(false);
        CookieManager.getInstance().setAcceptThirdPartyCookies(page, true);
        page.setWebChromeClient(new WebChromeClient());
        page.setWebViewClient(new WebViewClient() {
            @Override
            public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                return follow(request.getUrl().toString());
            }

            @Override
            public void onPageStarted(WebView view, String url, Bitmap icon) { showHost(url); }
        });
        page.loadUrl(address.toString());
    }

    private void showHost(String url) {
        Uri at = Uri.parse(url);
        host.setText(("https".equals(at.getScheme()) ? "\uD83D\uDD12 " : "") + (at.getHost() == null ? "" : at.getHost()));
    }

    /** True when the page may not go there itself. */
    private boolean follow(String url) {
        if (url.startsWith("https://")) return false;
        String result = url;
        if (url.startsWith("intent:")) {
            try {
                Uri data = Intent.parseUri(url, Intent.URI_INTENT_SCHEME).getData();
                result = data == null ? "" : data.toString();
            } catch (java.net.URISyntaxException invalid) {
                result = "";
            }
        }
        if (Native.isCallback(result)) {
            Native.signInLink(result);
            Log.i("Venture", "Meta's page returned a sign-in result to Venture");
            // The next account starts from a signed-out page.
            CookieManager.getInstance().removeAllCookies(null);
            finish();
        }
        return true;
    }

    @Override
    public void onBackPressed() {
        if (page != null && page.canGoBack()) page.goBack();
        else finish();
    }

    @Override
    protected void onDestroy() {
        if (page != null) page.destroy();
        super.onDestroy();
    }
}
