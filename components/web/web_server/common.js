// Ham tu dong chen giao dien trang thai
function initHeartbeat() {
    var connHtml = '<div class="conn-status" id="connStatus"><span class="dot" id="connDot"></span><span id="connText">Connecting...</span></div>';
    document.body.insertAdjacentHTML('beforeend', connHtml);
    checkConnection();
    setInterval(checkConnection, 3000);
}

// Ham gui request
function checkConnection() {
    fetch('/ping', { cache: 'no-store' })
        .then(function (response) {
            updateConnUI(response.ok);
        })
        .catch(function (error) {
            updateConnUI(false);
        });
}

// Ham cap nhat UI
function updateConnUI(isOnline) {
    var dot = document.getElementById("connDot");
    var txt = document.getElementById("connText");
    if (!dot || !txt) return;

    dot.className = isOnline ? "dot online" : "dot offline";
    txt.innerText = isOnline ? "Connected" : "Disconnected";
    txt.style.color = isOnline ? "#28a745" : "#dc3545";
}

// Goi truc tiep
initHeartbeat();