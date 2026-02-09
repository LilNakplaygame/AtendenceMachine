const MASTER_DB_ID = "1oZqDZL-zgtxDX7aIFAT--R2hbxfWEX9K4d2if8oW1bo";
const MAP_SHEET_NAME = "Device_Config";

const TARGET_MEMBERS_SHEET = "MEMBERS";
const TARGET_LOG_SHEET = "ATTENDANCE_LOG";
const VERSION_CELL = "Z1";

function doPost(e) {
  try {
    const action = e.parameter.action || "";
    const serial = e.parameter.serial || "UNKNOWN";

    let body = null;
    try {
      body = JSON.parse(e.postData.contents);
    } catch (err) {
      body = e.postData.contents;
    }

    if (action === "setup") return handleSetup(body, serial);

    const sh = SpreadsheetApp.getActiveSpreadsheet();
    const shStu = sh.getSheetByName(TARGET_MEMBERS_SHEET);
    const shLog = sh.getSheetByName(TARGET_LOG_SHEET);

    if (!shStu) throw new Error("Sheet not found: " + TARGET_MEMBERS_SHEET);
    if (!shLog) throw new Error("Sheet not found: " + TARGET_LOG_SHEET);

    if (action === "check_version") return handleCheckVersion(shStu);
    if (action === "get_users_csv" || action === "get_users") return handleListCSV(shStu);
    if (action === "upload_logs") return handleUploadLogs(body, serial, shLog);
    if (action === "enroll") return handleEnroll(body, shStu);
    if (action === "delete") return handleDelete(body, shStu);
    if (action === "update") return handleUpdate(body, shStu);
    if (action === "log") return handleLog(body, serial, shLog);

    if (Array.isArray(body)) {
      return handleLog(body, serial, shLog);
    }

    return jsonOut_({ result: "error", message: "Unknown action: " + action });

  } catch (error) {
    return jsonOut_({ result: "error", message: error.message });
  }
}

function doGet(e) {
  try {
    const action = e.parameter.action || "";
    const serial = e.parameter.serial || "UNKNOWN";

    const sh = SpreadsheetApp.getActiveSpreadsheet();
    const shStu = sh.getSheetByName(TARGET_MEMBERS_SHEET);
    const shLog = sh.getSheetByName(TARGET_LOG_SHEET);

    if (!shStu) throw new Error("Sheet not found: " + TARGET_MEMBERS_SHEET);
    if (!shLog) throw new Error("Sheet not found: " + TARGET_LOG_SHEET);

    if (action === "check_version") return handleCheckVersion(shStu);
    if (action === "get_users_csv" || action === "get_users") return handleListCSV(shStu);

    return jsonOut_({ result: "error", message: "Unknown GET action: " + action });

  } catch (error) {
    return jsonOut_({ result: "error", message: error.message });
  }
}

function getTargetSpreadsheet_(serial) {
  const cache = CacheService.getScriptCache();

  const cachedId = cache.get(serial);
  if (cachedId) {
    try {
      return SpreadsheetApp.openById(cachedId);
    } catch (e) {
      cache.remove(serial);
    }
  }

  const masterSS = SpreadsheetApp.openById(MASTER_DB_ID);
  let mapSheet = masterSS.getSheetByName(MAP_SHEET_NAME);

  if (!mapSheet) {
    mapSheet = masterSS.insertSheet(MAP_SHEET_NAME);
    mapSheet.appendRow(["device_serial", "target_sheet_id", "created_at", "owner_email"]);
    return null;
  }

  const data = mapSheet.getDataRange().getValues();
  for (let i = data.length - 1; i >= 1; i--) {
    if (String(data[i][0]).trim() === serial) {
      const targetId = String(data[i][1]).trim();
      cache.put(serial, targetId, 21600);
      return SpreadsheetApp.openById(targetId);
    }
  }
  return null;
}

// =======================================================
// UTILITIES
// =======================================================
function ensureTargetSheets_(ss) {
  const shStu = ss.getSheetByName(TARGET_MEMBERS_SHEET) || ss.insertSheet(TARGET_MEMBERS_SHEET);
  const shLog = ss.getSheetByName(TARGET_LOG_SHEET) || ss.insertSheet(TARGET_LOG_SHEET);

  if (shStu.getLastRow() === 0) {
    shStu.getRange(1, 1, 1, 7)
      .setValues([["member_id", "name", "department", "finger_id", "rfid_uid", "birthday", "gender"]]);
    shStu.getRange("F:G").setNumberFormat("@");
  }

  if (shLog.getLastRow() === 0) {
    shLog.getRange(1, 1, 1, 3).setValues([["timestamp", "member_id", "name"]]);
    shLog.getRange("A:A").setNumberFormat("@");
  }
  return { shStu, shLog };
}

function handleCheckVersion(shStu) {
  try {
    const version = shStu.getRange(VERSION_CELL).getValue();
    const versionStr = version ? String(version) : "1";

    Logger.log("Version check: " + versionStr);
    return jsonOut_({
      result: "success",
      version: versionStr
    });
  } catch (err) {
    Logger.log("handleCheckVersion error: " + err.message);
    return jsonOut_({
      result: "error",
      message: err.message
    });
  }
}

function handleSetup(body, serial) {
  try {
    const userEmail = body.user_email;

    if (!userEmail || userEmail.trim() === "") {
      return jsonOut_({ result: "error", message: "Missing user_email" });
    }

    const ss = SpreadsheetApp.getActiveSpreadsheet();

    try {
      ss.addEditor(userEmail);
      Logger.log("Added editor: " + userEmail + " for device: " + serial);
    } catch (e) {
      return jsonOut_({ result: "error", message: "Failed to add email: " + e.message });
    }

    const sheetUrl = ss.getUrl();

    return jsonOut_({
      result: "success",
      sheet_url: sheetUrl,
      message: "Device configured successfully"
    });

  } catch (err) {
    return jsonOut_({ result: "error", message: "Setup error: " + err.message });
  }
}

// NEW: Check data version
function handleCheckVersion(shStu) {
  try {
    const version = shStu.getRange(VERSION_CELL).getValue() || "1";
    return jsonOut_({ version: String(version) });
  } catch (e) {
    return jsonOut_({ version: "1" });
  }
}

// NEW: List users in CSV format (optimized for ESP32)
function handleListCSV(shStu) {
  try {
    const last = shStu.getLastRow();
    if (last < 2) {
      return ContentService.createTextOutput("")
        .setMimeType(ContentService.MimeType.TEXT);
    }

    // Read all data (member_id, name, department, finger_id, rfid_uid, birthday, gender)
    const data = shStu.getRange(2, 1, last - 1, 7).getValues();

    // Convert to CSV: id|name|class|finger_id|rfid|dob|gender
    const csv = data.map(r => {
      const id = cellToString(r[0]);
      const name = cellToString(r[1]);
      const dept = cellToString(r[2]);
      const fingerId = cellToString(r[3]);
      const rfidUid = cellToString(r[4]);
      const dob = cellToString(r[5]);
      const gender = cellToString(r[6]);

      return `${id}|${name}|${dept}|${fingerId}|${rfidUid}|${dob}|${gender}`;
    }).join('\n');

    return ContentService.createTextOutput(csv)
      .setMimeType(ContentService.MimeType.TEXT);
  } catch (e) {
    return ContentService.createTextOutput("ERROR: " + e.message)
      .setMimeType(ContentService.MimeType.TEXT);
  }
}

// 1) LIST
function handleList(shStu) {
  const last = shStu.getLastRow();
  if (last < 2) return jsonOut_([]);

  const data = shStu.getRange(2, 1, last - 1, 7).getValues();
  const out = data.map(r => ({
    member_id: cellToString(r[0]),
    name: cellToString(r[1]),
    department: cellToString(r[2]),
    finger_id: cellToString(r[3]),
    rfid_uid: cellToString(r[4]),
    birthday: cellToString(r[5]),
    gender: cellToString(r[6]),
  }));
  return jsonOut_(out);
}

// 2) ENROLL
function handleEnroll(body, shStu) {
  try {
    const member_id = (body.member_id || "").trim();
    const fullname = (body.name || "").trim();
    const department = (body.department || "").trim();
    const finger_id = body.finger_id;
    const rfid_uid = (body.rfid_uid || "").trim();
    const birthdayVal = formatDateStr_(body.birthday);
    const genderVal = parseGender_(body.ismale);

    if (!member_id || !fullname || !department || finger_id === undefined) {
      return jsonOut_({ result: "error", message: "Missing fields" });
    }

    const lock = LockService.getScriptLock();
    lock.tryLock(5000);
    try {
      shStu.appendRow([member_id, fullname, department, finger_id, rfid_uid, birthdayVal, genderVal]);
      return jsonOut_({ result: "success", message: "member enrolled", member_id });

    } finally {
      autoResizeCols_(shStu);
      lock.releaseLock();
    }
  } catch (err) {
    return jsonOut_({ result: "error", message: "Enroll error: " + err.message });
  }
}

// 3) DELETE
function handleDelete(body, shStu) {
  try {
    const member_id = (body.member_id || "").trim();
    const finger_id = (body.finger_id ?? "").toString().trim();
    if (!member_id && !finger_id) return jsonOut_({ result: "error", message: "Missing id" });

    const lock = LockService.getScriptLock();
    lock.tryLock(5000);
    try {
      const last = shStu.getLastRow();
      if (last < 2) return jsonOut_({ result: "error", message: "Empty sheet" });

      const data = shStu.getRange(2, 1, last - 1, 7).getValues();
      let targetRow = -1;

      for (let i = 0; i < data.length; i++) {
        const rowmember_id = String(data[i][0] || "").trim();
        const rowFinger = String(data[i][3] || "").trim();
        const member_idOk = member_id ? (rowmember_id === member_id) : true;
        const fingerOk = finger_id ? (rowFinger === finger_id) : true;

        if (member_idOk && fingerOk) {
          targetRow = 2 + i;
          break;
        }
      }

      if (targetRow === -1) return jsonOut_({ result: "error", message: "Not found" });

      shStu.deleteRow(targetRow);
      return jsonOut_({ result: "success", message: "Deleted" });
    } finally {
      autoResizeCols_(shStu);
      lock.releaseLock();
    }
  } catch (err) {
    return jsonOut_({ result: "error", message: "Delete error: " + err.message });
  }
}

// 4) UPDATE
function handleUpdate(body, shStu) {
  try {
    const member_id = (body.member_id || "").trim();
    const fullname = (body.fullname || body.name || "").trim();
    const department = (body.department || "").trim();
    const finger_id = (body.finger_id !== undefined && body.finger_id !== null) ? String(body.finger_id).trim() : "";
    const rfid_uid = (body.rfid_uid || "").trim();
    const birthdayVal = formatDateStr_(body.birthday);
    const genderVal = parseGender_(body.ismale);

    if (!member_id) return jsonOut_({ result: "error", message: "Missing member_id" });

    const lock = LockService.getScriptLock();
    lock.tryLock(5000);

    try {
      const last = shStu.getLastRow();
      if (last >= 2) {
        const listmember_id = shStu.getRange(2, 1, last - 1, 1).getValues();
        for (let i = listmember_id.length - 1; i >= 0; i--) {
          const currentmember_id = String(listmember_id[i][0] || "").trim();
          if (currentmember_id === member_id) {
            shStu.deleteRow(i + 2);
            break;
          }
        }
      }
      shStu.appendRow([member_id, fullname, department, finger_id, rfid_uid, birthdayVal, genderVal]);
      return jsonOut_({ result: "success", message: "Overwritten", member_id });

    } finally {
      autoResizeCols_(shStu);
      lock.releaseLock();
    }
  } catch (err) {
    return jsonOut_({ result: "error", message: "Update error: " + err.message });
  }
}

// 5) LOG
function handleLog(body, shLog) {
  try {
    const items = Array.isArray(body) ? body : [body];
    const rows = [];
    const lock = LockService.getScriptLock();
    lock.tryLock(5000);
    try {
      for (const item of items) {
        let ts = null;
        if (item.time) {
          const tNum = Number(item.time);
          if (!isNaN(tNum)) ts = new Date(tNum < 1e12 ? tNum * 1000 : tNum);
        }
        if (!ts) {
          const tsInput = (item.timestamp || "");
          ts = tsInput ? new Date(tsInput) : new Date();
        }
        const tsStr = Utilities.formatDate(ts, "GMT+7", "yyyy-MM-dd HH:mm:ss");

        const member_id = String(item.member_id || "").trim();
        const name = String(item.name || item.fullname || "").trim();

        rows.push([tsStr, member_id, name]);
      }

      if (rows.length > 0) {
        const start = shLog.getLastRow() + 1;
        shLog.getRange(start, 1, rows.length, 3).setValues(rows);
      }
    } finally {
      lock.releaseLock();
    }
    return jsonOut_({ result: "success", appended: rows.length });
  } catch (err) {
    return jsonOut_({ result: "error", message: "Log error: " + err.message });
  }
}

function handleUploadLogs(body, serial, shLog) {
  try {
    const deviceSerial = serial || "UNKNOWN";
    const csvData = typeof body === 'string' ? body : (body.csv_data || "");

    if (!csvData || csvData.trim().length === 0) {
      return jsonOut_({ result: "success", message: "No logs to upload" });
    }

    const lines = csvData.trim().split('\n');
    const rows = [];

    for (const line of lines) {
      if (!line.trim()) continue;

      const parts = line.split('|');
      if (parts.length < 3) continue;

      const timeVal = parts[0].trim();
      const mssv = parts[1].trim();
      const name = parts[2].trim();

      let ts = null;
      const tNum = Number(timeVal);
      if (!isNaN(tNum)) {
        ts = new Date(tNum < 1e12 ? tNum * 1000 : tNum);
      }
      if (!ts) ts = new Date();

      const tsStr = Utilities.formatDate(ts, "GMT+7", "yyyy-MM-dd HH:mm:ss");

      rows.push([tsStr, deviceSerial, mssv, name]);
    }

    if (rows.length === 0) {
      return jsonOut_({ result: "success", message: "No valid logs" });
    }

    const lock = LockService.getScriptLock();
    lock.tryLock(5000);
    try {
      const start = shLog.getLastRow() + 1;
      shLog.getRange(start, 1, rows.length, 4).setValues(rows);
    } finally {
      lock.releaseLock();
    }

    return jsonOut_({ result: "success", uploaded: rows.length, device: deviceSerial });

  } catch (err) {
    return jsonOut_({ result: "error", message: "Batch upload error: " + err.message });
  }
}

// 6) ADD EMAIL (Đã sửa lỗi logic tìm cột trống)
function handleAddEmail(serial, emailToAdd) {
  if (!serial) return jsonOut_({ result: "error", message: "Missing serial" });
  if (!emailToAdd || String(emailToAdd).trim() === "") {
    return jsonOut_({ result: "error", message: "Missing email to add" });
  }

  const lock = LockService.getScriptLock();
  lock.tryLock(10000);

  try {
    const masterSS = SpreadsheetApp.openById(MASTER_DB_ID);
    const mapSheet = masterSS.getSheetByName(MAP_SHEET_NAME);

    if (!mapSheet) return jsonOut_({ result: "error", message: "System error: Map sheet not found" });

    const data = mapSheet.getDataRange().getValues();

    let targetId = null;
    let rowIndex = -1;

    // Tìm dòng chứa Serial
    for (let i = 1; i < data.length; i++) {
      if (String(data[i][0]).trim() === serial) {
        targetId = String(data[i][1]).trim();
        rowIndex = i;
        break;
      }
    }

    if (!targetId || rowIndex === -1) {
      return jsonOut_({ result: "error", message: "Device not found" });
    }

    try {
      const targetSS = SpreadsheetApp.openById(targetId);
      targetSS.addEditor(emailToAdd);
    } catch (e) {
      return jsonOut_({ result: "error", message: "Failed to share. Invalid email?" });
    }

    const currentRow = data[rowIndex];
    let writeColIndex = -1;

    for (let c = 3; c < currentRow.length; c++) {
      const cellValue = String(currentRow[c]).trim();

      if (cellValue === emailToAdd) {
        return jsonOut_({ result: "error", message: "Email already exists in database" });
      }

      if (cellValue === "" && writeColIndex === -1) {
        writeColIndex = c;
      }
    }

    if (writeColIndex === -1) {
      writeColIndex = currentRow.length;
    }

    mapSheet.getRange(rowIndex + 1, writeColIndex + 1).setValue(emailToAdd);

    return jsonOut_({
      result: "success",
      message: "Email added to Sheet permission and Master DB",
      serial: serial,
      added_email: emailToAdd,
    });

  } catch (e) {
    return jsonOut_({ result: "error", message: "Error: " + e.message });
  } finally {
    lock.releaseLock();
  }
}

function cellToString(v) {
  if (v instanceof Date) {
    return Utilities.formatDate(v, "GMT+7", "dd/MM/yyyy");
  }
  return (v === null || v === undefined) ? "" : String(v).trim();
}

function autoResizeCols_(sheet) {
  try {
    sheet.autoResizeColumns(1, 7);
  } catch (e) { }
}


function formatDateStr_(val) {
  if (!val) return "";
  let d = null;
  const num = Number(val);

  if (!isNaN(num) && num > 0) {
    d = new Date(num < 1e12 ? num * 1000 : num);
  } else {
    d = new Date(val);
  }

  if (!d || isNaN(d.getTime())) return "";
  return Utilities.formatDate(d, "GMT+7", "dd/MM/yyyy");
}

function parseGender_(val) {
  if (val === undefined || val === null || val === "") return "";
  const s = String(val).toLowerCase();
  if (s === "1" || s === "true") return "Nam";
  if (s === "0" || s === "false") return "Nữ";
  return s;
}

function jsonOut_(obj) {
  return ContentService
    .createTextOutput(JSON.stringify(obj))
    .setMimeType(ContentService.MimeType.JSON);
}