let isHeartbeatPaused = false; // Pause flag

function initHeartbeat() {
    var connHtml = '<div class="conn-status" id="connStatus"><span class="dot" id="connDot"></span><span id="connText">Connecting...</span></div>';
    document.body.insertAdjacentHTML('beforeend', connHtml);
    checkConnection();
    setInterval(checkConnection, 3000);
}

// Enable this flag from wifi_manager.html on Submit
window.pauseHeartbeat = function () {
    isHeartbeatPaused = true;
};

function checkConnection() {
    if (isHeartbeatPaused) return; // Stop pinging while switching networks!

    fetch('/ping', { cache: 'no-store' })
        .then(function (response) {
            updateConnUI(response.ok);
        })
        .catch(function (error) {
            updateConnUI(false);
        });
}

function updateConnUI(isOnline) {
    var dot = document.getElementById("connDot");
    var txt = document.getElementById("connText");
    if (!dot || !txt) return;

    dot.className = isOnline ? "dot online" : "dot offline";
    txt.innerText = isOnline ? "Connected" : "Disconnected";
    txt.style.color = isOnline ? "#28a745" : "#dc3545";
}

// Initialize on load
initHeartbeat();

// =================================================================
// TÍNH NĂNG TỰ ĐỘNG ĐĂNG XUẤT SAU 5 PHÚT KHÔNG HOẠT ĐỘNG
// =================================================================
function setupAutoLogout() {
    // Nếu đang ở trang Login (/) thì không cần đếm giờ đăng xuất
    if (window.location.pathname === '/') return;

    let timeoutTimer;
    const TIMEOUT_MS = 5 * 60 * 1000; // 5 phút = 300.000 mili-giây

    // Hàm thực hiện đăng xuất
    function performLogout() {
        alert("⏳ Bạn đã không thao tác trong 5 phút. Hệ thống tự động đăng xuất để bảo mật!");

        // Gọi API xóa Cookie trên ESP32
        fetch('/api/logout', { method: 'POST' })
            .then(() => {
                // Đá văng về trang Login
                window.location.href = '/';
            })
            .catch(() => {
                window.location.href = '/';
            });
    }

    // Hàm reset lại đồng hồ mỗi khi có thao tác
    function resetTimer() {
        clearTimeout(timeoutTimer);
        timeoutTimer = setTimeout(performLogout, TIMEOUT_MS);
    }

    // Lắng nghe mọi hành động của người dùng (Chuột, Bàn phím, Cuộn trang)
    window.onload = resetTimer;
    document.onmousemove = resetTimer;
    document.onkeypress = resetTimer;
    document.onclick = resetTimer;
    document.onscroll = resetTimer;
}

// Kích hoạt tính năng
setupAutoLogout();