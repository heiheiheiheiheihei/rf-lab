package dev.rflab.watch;

import android.app.Activity;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;

/**
 * Minimal DIV (BLE-only) client for OPPO Watch 2.
 *
 * <p>DIV speaks JSON envelopes over the same RF-Lab GATT service as the C3, but
 * with target="div". This screen intentionally covers the field MVP: link,
 * PIN, state, Sub-GHz capture/replay/stop. The phone app owns the full 49-tool
 * panel set; the watch stays a one-screen remote.
 */
public final class DivWatchActivity extends Activity implements BleClient.Listener {
    private static final int REQ_PERMS = 51;
    private static final String PIN_DEFAULT = "1234";

    private final Handler main = new Handler(Looper.getMainLooper());
    private final List<BleClient.Device> devices = new ArrayList<>();

    private BleClient ble;
    private TextView status;
    private TextView log;
    private LinearLayout deviceBox;
    private EditText pin;
    private Button auth;
    private Button capture;
    private Button replay;
    private Button stop;
    private Button connect;

    private boolean connected;
    private boolean authed;
    private boolean scanning;
    private int cseq = 1;
    private String fw = "";
    private String toolState = "idle";
    private String lastTool = "";
    private double freqMhz = 433.92;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        buildUi();
        ble = new BleClient(this, this);
        if (!getPackageManager().hasSystemFeature(PackageManager.FEATURE_BLUETOOTH_LE)) {
            status.setText("NO BLE HARDWARE");
            return;
        }
        if (!hasPerms()) requestPermissions(BleClient.requiredPermissions(), REQ_PERMS);
    }

    private void buildUi() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(16, 12, 16, 12);
        root.setBackgroundColor(Color.rgb(7, 9, 6));

        TextView title = new TextView(this);
        title.setText("RF-LAB // DIV");
        title.setTextColor(Color.rgb(255, 176, 0));
        title.setTextSize(18);
        title.setGravity(Gravity.CENTER);
        root.addView(title);

        status = new TextView(this);
        status.setText("OFFLINE // 扫描连接 RF-Lab-DIV");
        status.setTextColor(Color.rgb(236, 230, 212));
        status.setTextSize(13);
        status.setPadding(0, 8, 0, 8);
        root.addView(status);

        deviceBox = new LinearLayout(this);
        deviceBox.setOrientation(LinearLayout.VERTICAL);
        root.addView(deviceBox);

        LinearLayout pinRow = new LinearLayout(this);
        pinRow.setOrientation(LinearLayout.HORIZONTAL);
        pin = new EditText(this);
        pin.setInputType(InputType.TYPE_CLASS_NUMBER);
        pin.setText(PIN_DEFAULT);
        pin.setTextSize(14);
        pin.setLayoutParams(new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
        auth = new Button(this);
        auth.setText("AUTH");
        auth.setOnClickListener(v -> sendAuth());
        pinRow.addView(pin);
        pinRow.addView(auth);
        root.addView(pinRow);

        LinearLayout row1 = new LinearLayout(this);
        row1.setOrientation(LinearLayout.HORIZONTAL);
        Button scan = new Button(this);
        scan.setText("SCAN");
        scan.setOnClickListener(v -> startScan());
        connect = new Button(this);
        connect.setText("LINK");
        connect.setOnClickListener(v -> connectFirst());
        row1.addView(scan);
        row1.addView(connect);
        root.addView(row1);

        LinearLayout row2 = new LinearLayout(this);
        row2.setOrientation(LinearLayout.HORIZONTAL);
        capture = new Button(this);
        capture.setText("CAP 433.92");
        capture.setOnClickListener(v -> capture());
        replay = new Button(this);
        replay.setText("REPLAY");
        replay.setOnClickListener(v -> replay());
        row2.addView(capture);
        row2.addView(replay);
        root.addView(row2);

        stop = new Button(this);
        stop.setText("STOP");
        stop.setOnClickListener(v -> sendCmd("stop", "{}", false));
        root.addView(stop);

        Button band = new Button(this);
        band.setText("BAND");
        band.setOnClickListener(v -> {
            freqMhz = freqMhz == 433.92 ? 315 : 433.92;
            capture.setText("CAP " + freqMhz);
        });
        root.addView(band);
        for (Button b : new Button[]{auth, scan, connect, capture, replay, stop, band}) {
            b.setTextSize(11);
            b.setPadding(6, 4, 6, 4);
            b.setMinHeight(0);
            b.setMinimumHeight(0);
        }

        log = new TextView(this);
        log.setTextColor(Color.rgb(180, 174, 150));
        log.setTextSize(10);
        log.setText("DIV BLE // waiting");
        root.addView(log, new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, 120));

        // The watch viewport is 402x476; keep every control reachable by scrolling.
        ScrollView page = new ScrollView(this);
        page.addView(root);
        setContentView(page);
        pin.clearFocus();
        setConnected(false);
    }

    private boolean hasPerms() {
        for (String p : BleClient.requiredPermissions()) {
            if (checkSelfPermission(p) != PackageManager.PERMISSION_GRANTED) return false;
        }
        return true;
    }

    @Override
    public void onRequestPermissionsResult(int req, String[] perms, int[] grants) {
        super.onRequestPermissionsResult(req, perms, grants);
        if (req == REQ_PERMS && !hasPerms()) {
            status.setText("BLE 权限未授予");
        }
    }

    private void startScan() {
        if (!hasPerms()) {
            requestPermissions(BleClient.requiredPermissions(), REQ_PERMS);
            return;
        }
        scanning = true;
        deviceBox.removeAllViews();
        status.setText("SCANNING…");
        ble.scan();
        main.postDelayed(() -> {
            if (scanning) {
                scanning = false;
                status.setText(devices.isEmpty() ? "未发现 RF-Lab-DIV" : "选择设备");
            }
        }, 12000);
    }

    private void connectFirst() {
        if (devices.isEmpty()) {
            startScan();
            return;
        }
        BleClient.Device d = devices.get(0);
        status.setText("连接 " + d.name + "…");
        ble.connect(d.address);
    }

    private void setConnected(boolean on) {
        connected = on;
        authed = false;
        capture.setEnabled(on && authed);
        replay.setEnabled(on && authed);
        stop.setEnabled(on && authed);
        auth.setEnabled(on);
        pin.setEnabled(on);
        status.setText(on ? "CONNECTED // 输入 PIN 鉴权" : "OFFLINE");
    }

    private void sendAuth() {
        if (!connected) return;
        String p = pin.getText().toString().trim();
        try {
            send(new JSONObject().put("t", "auth").put("pin", p).put("cseq", cseq++));
        } catch (JSONException ignored) {
        }
    }

    private void capture() {
        sendCmd("capture", "{\"freq\":" + freqMhz + ",\"repeat\":3}", false);
    }

    private void replay() {
        sendCmd("replay", "{\"freq\":" + freqMhz + ",\"repeat\":3}", true);
    }

    /** One place for the DIV Sub-GHz MVP commands; danger actions carry arm/confirm. */
    private void sendCmd(String action, String paramsJson, boolean danger) {
        if (!connected || !authed) {
            log("未鉴权");
            return;
        }
        try {
            JSONObject o = new JSONObject()
                    .put("t", "cmd").put("tool", "subghz.replay").put("action", action)
                    .put("cseq", cseq++).put("params", new JSONObject(paramsJson));
            if (danger) o.put("arm", 1).put("confirm", "replay");
            send(o);
            log(">> " + action + " " + paramsJson);
        } catch (JSONException e) {
            log("bad cmd " + e.getMessage());
        }
    }

    private void send(JSONObject o) {
        if (!connected) return;
        ble.send(o.toString());
    }

    private void log(String s) {
        log.append("\n" + s);
        int n = log.getText().length();
        if (n > 6000) log.setText(log.getText().subSequence(n - 6000, n));
    }

    private void handleLine(String line) {
        JSONObject m;
        try {
            m = new JSONObject(line);
        } catch (JSONException e) {
            return;
        }
        String t = m.optString("t");
        if ("hello".equals(t)) {
            fw = m.optString("fw");
            status.setText("CONNECTED // fw " + fw + " // AUTH");
        } else if ("auth".equals(t)) {
            authed = m.optBoolean("ok");
            capture.setEnabled(authed);
            replay.setEnabled(authed);
            stop.setEnabled(authed);
            status.setText(authed ? "ONLINE // " + fw : "PIN 错误");
            if (authed) log("AUTH OK");
        } else if ("state".equals(t)) {
            JSONObject d = m.optJSONObject("data");
            if (d != null) {
                JSONObject tool = d.optJSONObject("tool");
                if (tool != null) {
                    toolState = tool.optString("state", toolState);
                    lastTool = tool.optString("id", lastTool);
                    status.setText("ONLINE // " + lastTool + " " + toolState + " // " + fw);
                }
            }
        } else if ("ack".equals(t)) {
            int code = m.optInt("code", -1);
            log("ACK " + m.optInt("cseq") + " code=" + code + " " + m.optString("line"));
        } else if ("event".equals(t)) {
            log(("done".equals(m.optString("kind")) ? "OK " : "EV ") + m.optString("tool")
                    + " " + m.optString("action") + " " + m.optString("line"));
        } else if ("err".equals(t)) {
            log("ERR code=" + m.optInt("code") + " " + m.optString("line"));
        }
    }

    // ---- BleClient.Listener ----

    @Override
    public void onScan(List<BleClient.Device> list) {
        devices.clear();
        devices.addAll(list);
        deviceBox.removeAllViews();
        for (BleClient.Device d : list) {
            Button b = new Button(this);
            b.setText(d.name + "  " + d.rssi + "dBm");
            b.setOnClickListener(v -> {
                status.setText("连接 " + d.name + "…");
                ble.connect(d.address);
            });
            deviceBox.addView(b);
        }
        status.setText(list.isEmpty() ? "未发现设备" : "选择设备连接");
    }

    @Override
    public void onScanStopped() {
        scanning = false;
    }

    @Override
    public void onConnected(String name, String address) {
        setConnected(true);
        log("LINK " + name);
    }

    @Override
    public void onDisconnected() {
        setConnected(false);
        log("DISCONNECTED");
    }

    @Override
    public void onLine(String line) {
        handleLine(line);
    }

    @Override
    public void onError(String message) {
        status.setText("ERR " + message);
        log("ERR " + message);
    }
}
