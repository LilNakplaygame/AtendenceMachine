let isHeartbeatPaused = false;
let isLogoutPaused = false;
let failCount = 0; // Đếm số lần mất kết nối liên tiếp

function initHeartbeat() {
    // 1. Giao diện chấm Xanh/Đỏ ở góc dưới
    var connHtml = '<div class="conn-status" id="connStatus"><span class="dot" id="connDot"></span><span id="connText">Connecting...</span></div>';
    document.body.insertAdjacentHTML('beforeend', connHtml);

    // 2. Giao diện Màn hình Đen cảnh báo ngủ đông (Ẩn mặc định)
    var overlayHtml = `
        <div id="offlineOverlay" style="display:none; position:fixed; top:0; left:0; width:100%; height:100%; background:rgba(0,0,0,0.85); z-index:99999; justify-content:center; align-items:center; flex-direction:column; color:white; font-family:sans-serif; text-align:center; padding:20px;">
            <div style="font-size: 60px; margin-bottom: 20px;">💤</div>
            <h2 style="color: #ff9800; margin-bottom: 10px; font-size: 28px;">CONNECTION LOST</h2>
            <p style="font-size: 16px; max-width: 450px; line-height: 1.5; color: #ccc;">
                The device has turned off the Web Portal (5-minute timeout) to save power, or the Wi-Fi signal was lost.
            </p>
            <div style="background: #222; padding: 20px; border-radius: 8px; border: 1px dashed #555; margin-top: 25px; max-width: 450px; text-align: left;">
                <b style="color: #4CAF50; font-size: 16px;">👉 HOW TO RECONNECT:</b><br><br>
                <ol style="margin:0; padding-left:20px; color:#ddd; line-height: 1.8;">
                    <li>Walk to the Attendance Machine.</li>
                    <li><b>Press and Hold the physical button</b> for 3 seconds to wake up the Web Portal.</li>
                    <li>Come back here. This page will <b>automatically reconnect</b> when the device is ready.</li>
                </ol>
            </div>
            <p id="reconnectStatus" style="margin-top: 30px; font-size: 14px; color: #888;">Checking for device... (Retrying every 3s)</p>
        </div>
    `;
    document.body.insertAdjacentHTML('beforeend', overlayHtml);

    checkConnection();
    setInterval(checkConnection, 3000);
}

window.pauseHeartbeat = function () {
    isHeartbeatPaused = true;
};

window.pauseAutoLogout = function () {
    isLogoutPaused = true;
};

function checkConnection() {
    if (isHeartbeatPaused) return;

    fetch('/ping', { cache: 'no-store' })
        .then(function (response) {
            if (response.ok) {
                updateConnUI(true);
            } else {
                updateConnUI(false);
            }
        })
        .catch(function (error) {
            updateConnUI(false);
        });
}

function updateConnUI(isOnline) {
    var dot = document.getElementById("connDot");
    var txt = document.getElementById("connText");
    var overlay = document.getElementById("offlineOverlay");

    if (!dot || !txt || !overlay) return;

    if (isOnline) {
        failCount = 0; // Reset bộ đếm
        dot.className = "dot online";
        txt.innerText = "Connected";
        txt.style.color = "#28a745";

        // Tự động giấu màn hình đen đi nếu thiết bị online trở lại
        if (overlay.style.display === 'flex') {
            overlay.style.display = 'none';
        }
    } else {
        failCount++;
        dot.className = "dot offline";
        txt.innerText = "Disconnected";
        txt.style.color = "#dc3545";

        // Nếu rớt mạng 3 lần liên tiếp (9 giây), bung màn hình đen cảnh báo
        if (failCount >= 3) {
            overlay.style.display = 'flex';
        }
    }
}

initHeartbeat();

// =================================================================
// AUTO LOGOUT FEATURE AFTER 5 MINUTES OF INACTIVITY
// =================================================================
function setupAutoLogout() {
    if (window.location.pathname === '/') return;

    let timeoutTimer;
    const TIMEOUT_MS = 5 * 60 * 1000;

    function performLogout() {
        if (isLogoutPaused) return;

        alert("⏳ You have been inactive for 5 minutes. The system is automatically logging you out for security!");

        fetch('/api/logout', { method: 'POST' })
            .then(() => { window.location.href = '/'; })
            .catch(() => { window.location.href = '/'; });
    }

    function resetTimer() {
        if (isLogoutPaused) return;
        clearTimeout(timeoutTimer);
        timeoutTimer = setTimeout(performLogout, TIMEOUT_MS);
    }

    window.onload = resetTimer;
    document.onmousemove = resetTimer;
    document.onkeypress = resetTimer;
    document.onclick = resetTimer;
    document.onscroll = resetTimer;
    document.ontouchstart = resetTimer;
}

setupAutoLogout();