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
// AUTO LOGOUT FEATURE AFTER 5 MINUTES OF INACTIVITY
// =================================================================
function setupAutoLogout() {
    // If on the Login page (/), do not start the logout timer
    if (window.location.pathname === '/') return;

    let timeoutTimer;
    const TIMEOUT_MS = 5 * 60 * 1000; // 5 minutes = 300,000 milliseconds

    // Function to perform logout
    function performLogout() {
        alert("⏳ You have been inactive for 5 minutes. The system is automatically logging you out for security!");

        // Call API to clear Cookie on the ESP32
        fetch('/api/logout', { method: 'POST' })
            .then(() => {
                // Redirect back to the Login page
                window.location.href = '/';
            })
            .catch(() => {
                window.location.href = '/';
            });
    }

    // Function to reset the timer upon user activity
    function resetTimer() {
        clearTimeout(timeoutTimer);
        timeoutTimer = setTimeout(performLogout, TIMEOUT_MS);
    }

    // Listen to all user actions (Mouse, Keyboard, Scroll)
    window.onload = resetTimer;
    document.onmousemove = resetTimer;
    document.onkeypress = resetTimer;
    document.onclick = resetTimer;
    document.onscroll = resetTimer;
}

// Initialize the feature
setupAutoLogout();