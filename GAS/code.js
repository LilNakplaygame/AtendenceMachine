const SHEET_ID = "1oZqDZL-zgtxDX7aIFAT--R2hbxfWEX9K4d2if8oW1bo";
const STUDENTS_SHEET = "Students";
const LOG_SHEET = "Attendance_Log";

function cellToString(v) {
  return (v === null || v === undefined) ? "" : String(v).trim();
}

function autoResizeCols_(sheet) {
  try {
    sheet.autoResizeColumns(1, 5);
  } catch (e) {
  }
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

    // Backward-compat: nếu gửi mảng -> batch search + log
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
 *  HANDLERS
 ****************************/

// 1) LIST: trả về danh sách sinh viên (KHÔNG còn status)
function handleList(shStu) {
  const last = shStu.getLastRow();
  if (last < 2) return jsonOut_([]);

  const data = shStu.getRange(2, 1, last - 1, 5).getValues();
  const out = data.map(r => ({
    mssv: cellToString(r[0]),
    name: cellToString(r[1]),
    class: cellToString(r[2]),
    finger_id: cellToString(r[3]),  // giữ được "0"
    rfid_uid: cellToString(r[4]),
  }));
  return jsonOut_(out);
}


// 2) ENROLL: thêm/cập nhật sinh viên (KHÔNG ghi status)
function handleEnroll(body, shStu) {
  try {
    const mssv = (body.mssv || "").trim();
    const fullname = (body.fullname || body.name || "").trim();
    const clazz = (body.clazz || body.class || "").trim();
    const finger_id = body.finger_id;
    const rfid_uid = (body.rfid_uid || "").trim();

    if (!mssv || !fullname || !clazz || finger_id === undefined) {
      return jsonOut_({
        result: "error",
        message: "Missing required fields: mssv, fullname/name, class/clazz, finger_id"
      });
    }

    const lock = LockService.getScriptLock();
    lock.tryLock(5000);
    try {
      const last = shStu.getLastRow();

      // Thêm mới: 5 cột
      shStu.getRange(shStu.getLastRow() + 1, 1, 1, 5)
        .setValues([[mssv, fullname, clazz, finger_id, rfid_uid]]);

      return jsonOut_({
        result: "success",
        message: "Student enrolled successfully",
        mssv,
        finger_id,
        rfid_uid
      });

    } finally {
      autoResizeCols_(shStu);
      lock.releaseLock();
    }
  } catch (err) {
    return jsonOut_({ result: "error", message: "Enroll error: " + err.message });
  }
}

// 3) DELETE: xoá một dòng theo mssv hoặc finger_id (giữ nguyên logic, chỉ đọc 5 cột)
function handleDelete(body, shStu) {
  try {
    const mssv = (body.mssv || "").trim();
    const finger_id = (body.finger_id ?? "").toString().trim();
    if (!mssv && !finger_id) {
      return jsonOut_({ result: "error", message: "Missing identifier: require mssv or finger_id" });
    }

    const lock = LockService.getScriptLock();
    lock.tryLock(5000);
    try {
      const last = shStu.getLastRow();
      if (last < 2) return jsonOut_({ result: "error", message: "Students sheet is empty" });

      // Đọc 5 cột
      const data = shStu.getRange(2, 1, last - 1, 5).getValues();
      let targetRow = -1;
      let matched = null;

      for (let i = 0; i < data.length; i++) {
        const row = data[i];
        const rowMssv = String(row[0] || "").trim();
        const rowFinger = String(row[3] || "").trim();

        const mssvOk = mssv ? (rowMssv === mssv) : true;
        const fingerOk = finger_id ? (rowFinger === finger_id) : true;

        if (mssvOk && fingerOk) {
          targetRow = 2 + i;
          matched = { mssv: rowMssv, finger_id: rowFinger };
          break;
        }
      }

      if (targetRow === -1) {
        return jsonOut_({ result: "error", message: "Student not found" });
      }

      if (mssv && finger_id) {
        if (matched.mssv !== mssv || matched.finger_id !== finger_id) {
          return jsonOut_({ result: "error", message: "mssv and finger_id do not match the same row" });
        }
      }

      shStu.deleteRow(targetRow);
      return jsonOut_({
        result: "success",
        message: "Student deleted",
        mssv: matched.mssv,
        finger_id: matched.finger_id
      });

    } finally {
      autoResizeCols_(shStu);
      lock.releaseLock();
    }
  } catch (err) {
    return jsonOut_({ result: "error", message: "Delete error: " + err.message });
  }
}
function handleUpdate(body, shStu) {
  try {
    const mssv = (body.mssv || "").trim();
    const fullname = (body.fullname || body.name || "").trim();
    const clazz = (body.clazz || body.class || "").trim();

    const finger_id = (body.finger_id !== undefined && body.finger_id !== null)
      ? String(body.finger_id).trim()
      : "";
    const rfid_uid = (body.rfid_uid || "").trim();

    if (!mssv) {
      return jsonOut_({
        result: "error",
        message: "Missing required field: mssv"
      });
    }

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
      shStu.appendRow([mssv, fullname, clazz, finger_id, rfid_uid]);

      return jsonOut_({
        result: "success",
        message: "Student overwritten successfully",
        mssv,
        fullname,
        clazz,
        finger_id,
        rfid_uid
      });

    } finally {
      autoResizeCols_(shStu);
      lock.releaseLock();
    }

  } catch (err) {
    return jsonOut_({
      result: "error",
      message: "Update error: " + err.message
    });
  }
}

function handleLog(body, shLog) {
  try {
    // Có thể nhận 1 object hoặc array
    const items = Array.isArray(body) ? body : [body];
    const rows = [];
    const lock = LockService.getScriptLock();
    lock.tryLock(5000);
    try {
      for (const item of items) {
        // ===== 2) Chuẩn hóa timestamp =====
        let ts = null;

        // Format mới: field "time" là epoch (seconds hoặc ms)
        if (item.time !== undefined && item.time !== null && item.time !== "") {
          const tNum = Number(item.time);
          if (!isNaN(tNum)) {
            ts = new Date(tNum < 1e12 ? tNum * 1000 : tNum); // <1e12 → giây, else ms
          }
        }

        // Fallback: nếu không có "time" thì dùng "timestamp" (string) hoặc now
        if (!ts) {
          const tsInput = (item.timestamp || "");
          ts = tsInput ? parseDataLoose_(tsInput) : new Date();
        }

        const mssv = String(item.mssv || item.student_id || "").trim();
        const name = String(item.name || item.name || "").trim();
        // ===== 4) Ghi vào Attendance_Log: timestamp, mssv, name, finger_id, rfid_uid =====
        rows.push([ts, mssv, name]);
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
    return jsonOut_({ result: "error", message: "Search error: " + err.message });
  }
}



/****************************
 *  UTILITIES
 ****************************/
function ensureSheetsAndHeaders_() {
  const ss = SpreadsheetApp.openById(SHEET_ID);
  const shStu = ss.getSheetByName(STUDENTS_SHEET) || ss.insertSheet(STUDENTS_SHEET);
  const shLog = ss.getSheetByName(LOG_SHEET) || ss.insertSheet(LOG_SHEET);

  // Students: giờ CHUẨN chỉ 5 cột
  if (shStu.getLastRow() === 0) {
    shStu.getRange(1, 1, 1, 5)
      .setValues([["mssv", "name", "class", "finger_id", "rfid_uid"]]);
  }

  if (shLog.getLastRow() === 0) {
    shLog.getRange(1, 1, 1, 5)
      .setValues([["timestamp", "mssv", "name", "finger_id", "rfid_uid"]]);
    shLog.getRange("A:A").setNumberFormat("yyyy-mm-dd hh:mm:ss");
  }

  return { shStu, shLog };
}

function parseDataLoose_(s) {
  const str = String(s).trim();
  const isoish = str.includes(" ") ? str.replace(" ", "T") : str;
  const d = new Date(isoish);
  return isNaN(d.getTime()) ? new Date() : d;
}

function jsonOut_(obj) {
  return ContentService
    .createTextOutput(JSON.stringify(obj))
    .setMimeType(ContentService.MimeType.JSON);
}