const SHEET_ID = "1oZqDZL-zgtxDX7aIFAT--R2hbxfWEX9K4d2if8oW1bo";
const STUDENTS_SHEET = "Students";
const LOG_SHEET = "Attendance_Log";

// Hàm chuyển đổi dữ liệu ô sang chuỗi (tránh lỗi null/undefined)
function cellToString(v) {
  if (v instanceof Date) {
    // Nếu đọc ra là ngày tháng, trả về format dd/MM/yyyy
    return Utilities.formatDate(v, "GMT+7", "dd/MM/yyyy");
  }
  return (v === null || v === undefined) ? "" : String(v).trim();
}

function autoResizeCols_(sheet) {
  try {
    sheet.autoResizeColumns(1, 7);
  } catch (e) { }
}

function doPost(e) {
  try {
    const body = JSON.parse(e.postData.contents);
    const { shStu, shLog } = ensureSheetsAndHeaders_();

    if (!Array.isArray(body)) {
      const action = String(body.action || "").toLowerCase();
      if (action === "list") return handleList(shStu);
      if (action === "enroll") return handleEnroll(body, shStu);
      if (action === "delete") return handleDelete(body, shStu);
      if (action === "update") return handleUpdate(body, shStu);
      if (action === "log") return handleLog(body, shLog);
    }
    return handleLog(body, shLog);
  } catch (error) {
    return jsonOut_({ result: "error", message: error.message });
  }
}

function doGet(e) {
  try {
    const { shStu } = ensureSheetsAndHeaders_();
    return handleList(shStu);
  } catch (error) {
    return jsonOut_({ result: "error", message: error.message });
  }
}

/****************************
 * HANDLERS
 ****************************/

// 1) LIST
function handleList(shStu) {
  const last = shStu.getLastRow();
  if (last < 2) return jsonOut_([]);

  const data = shStu.getRange(2, 1, last - 1, 7).getValues();
  const out = data.map(r => ({
    mssv: cellToString(r[0]),
    name: cellToString(r[1]),
    class: cellToString(r[2]),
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
    const mssv = (body.mssv || "").trim();
    const fullname = (body.fullname || body.name || "").trim();
    const clazz = (body.clazz || body.class || "").trim();
    const finger_id = body.finger_id;
    const rfid_uid = (body.rfid_uid || "").trim();
    const birthdayVal = formatDateStr_(body.birthday);
    const genderVal = parseGender_(body.ismale);

    if (!mssv || !fullname || !clazz || finger_id === undefined) {
      return jsonOut_({ result: "error", message: "Missing fields" });
    }

    const lock = LockService.getScriptLock();
    lock.tryLock(5000);
    try {
      // const last = shStu.getLastRow();

      // if (last >= 2) {
      //   const rows = shStu.getRange(2, 1, last - 1, 7).getValues();
      //   for (let i = 0; i < rows.length; i++) {
      //     const rowMssv = String(rows[i][0] || "").trim();
      //     if (rowMssv === mssv) {
      //       shStu.getRange(2 + i, 2, 1, 6)
      //            .setValues([[fullname, clazz, finger_id, rfid_uid, birthdayVal, genderVal]]);

      //       return jsonOut_({ result: "success", message: "Student updated", mssv });
      //     }
      //   }
      // }

      shStu.appendRow([mssv, fullname, clazz, finger_id, rfid_uid, birthdayVal, genderVal]);
      return jsonOut_({ result: "success", message: "Student enrolled", mssv });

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
    const mssv = (body.mssv || "").trim();
    const finger_id = (body.finger_id ?? "").toString().trim();
    if (!mssv && !finger_id) return jsonOut_({ result: "error", message: "Missing id" });

    const lock = LockService.getScriptLock();
    lock.tryLock(5000);
    try {
      const last = shStu.getLastRow();
      if (last < 2) return jsonOut_({ result: "error", message: "Empty sheet" });

      const data = shStu.getRange(2, 1, last - 1, 7).getValues();
      let targetRow = -1;

      for (let i = 0; i < data.length; i++) {
        const rowMssv = String(data[i][0] || "").trim();
        const rowFinger = String(data[i][3] || "").trim();
        const mssvOk = mssv ? (rowMssv === mssv) : true;
        const fingerOk = finger_id ? (rowFinger === finger_id) : true;

        if (mssvOk && fingerOk) {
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
    const mssv = (body.mssv || "").trim();
    const fullname = (body.fullname || body.name || "").trim();
    const clazz = (body.clazz || body.class || "").trim();
    const finger_id = (body.finger_id !== undefined && body.finger_id !== null) ? String(body.finger_id).trim() : "";
    const rfid_uid = (body.rfid_uid || "").trim();
    const birthdayVal = formatDateStr_(body.birthday);
    const genderVal = parseGender_(body.ismale);

    if (!mssv) return jsonOut_({ result: "error", message: "Missing mssv" });

    const lock = LockService.getScriptLock();
    lock.tryLock(5000);

    try {
      const last = shStu.getLastRow();
      if (last >= 2) {
        const listMssv = shStu.getRange(2, 1, last - 1, 1).getValues();
        for (let i = listMssv.length - 1; i >= 0; i--) {
          const currentMssv = String(listMssv[i][0] || "").trim();
          if (currentMssv === mssv) {
            shStu.deleteRow(i + 2);
            break;
          }
        }
      }
      shStu.appendRow([mssv, fullname, clazz, finger_id, rfid_uid, birthdayVal, genderVal]);
      return jsonOut_({ result: "success", message: "Overwritten", mssv });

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
        // Format timestamp đẹp cho Log luôn
        const tsStr = Utilities.formatDate(ts, "GMT+7", "yyyy-MM-dd HH:mm:ss");

        const mssv = String(item.mssv || item.student_id || "").trim();
        const name = String(item.name || item.fullname || "").trim();

        rows.push([tsStr, mssv, name]);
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

/****************************
 * UTILITIES
 ****************************/

function ensureSheetsAndHeaders_() {
  const ss = SpreadsheetApp.openById(SHEET_ID);
  const shStu = ss.getSheetByName(STUDENTS_SHEET) || ss.insertSheet(STUDENTS_SHEET);
  const shLog = ss.getSheetByName(LOG_SHEET) || ss.insertSheet(LOG_SHEET);

  if (shStu.getLastRow() === 0) {
    shStu.getRange(1, 1, 1, 7)
      .setValues([["mssv", "name", "class", "finger_id", "rfid_uid", "birthday", "gender"]]);

    shStu.getRange("F:G").setNumberFormat("@");
  }

  if (shLog.getLastRow() === 0) {
    shLog.getRange(1, 1, 1, 3).setValues([["timestamp", "mssv", "name"]]);
    shLog.getRange("A:A").setNumberFormat("@"); // Set cột A là text để giữ format yyyy-mm-dd hh:mm:ss
  }

  return { shStu, shLog };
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

  // Quan trọng: Format cứng thành chuỗi theo GMT+7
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