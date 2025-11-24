/****************************
 *  GLOBAL CONSTANTS
 ****************************/
const SHEET_ID = "1_lJBTX_g_o_DDWeNj7JENBWlcvu3eYa9jFqKgj0E3oU";
const STUDENTS_SHEET = "Students";
const LOG_SHEET = "Attendance_Log";

/****************************
 *  ENTRYPOINTS
 ****************************/
function doPost(e) {
  try {
    const body = JSON.parse(e.postData.contents);
    const { shStu, shLog } = ensureSheetsAndHeaders_();

    // Router theo type (object). Nếu là mảng -> coi như batch "search" (log)
    if (!Array.isArray(body)) {
      const type = String(body.type || "").toLowerCase();
      if (type === "list")   return handleList(shStu);
      if (type === "enroll") return handleEnroll(body, shStu);
      if (type === "delete") return handleDelete(body, shStu);
      if (type === "search") return handleSearchAndLog(body, shStu, shLog);
    }

    // Backward-compat: nếu gửi mảng -> batch search + log
    return handleSearchAndLog(body, shStu, shLog);

  } catch (error) {
    return jsonOut_({ result: "error", message: error.message });
  }
}

// Tuỳ chọn: hỗ trợ GET /members/list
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

// 1) LIST: trả về danh sách sinh viên
function handleList(shStu) {
  const last = shStu.getLastRow();
  if (last < 2) return jsonOut_([]); // không có dữ liệu
  const data = shStu.getRange(2, 1, last - 1, 6).getValues();
  const out = data.map(r => ({
    mssv: String(r[0] || "").trim(),
    name: String(r[1] || "").trim(),
    class: String(r[2] || "").trim(),
    finger_id: String(r[3] || "").trim(),
    rfid_uid: String(r[4] || "").trim(),
    status: String(r[5] || "").trim(),
  }));
  return jsonOut_(out);
}

// 2) ENROLL: thêm/cập nhật sinh viên
function handleEnroll(body, shStu) {
  try {
    // Hỗ trợ cả fullname/name và clazz/class
    const mssv      = (body.mssv || "").trim();
    const fullname  = (body.fullname || body.name || "").trim();
    const clazz     = (body.clazz || body.class || "").trim();
    const finger_id = body.finger_id;
    const rfid_uid  = (body.rfid_uid || "").trim();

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
      if (last >= 2) {
        const rows = shStu.getRange(2, 1, last - 1, 6).getValues();
        for (let i = 0; i < rows.length; i++) {
          const rowIdx = 2 + i;
          const rowMssv = String(rows[i][0] || "").trim();

          if (rowMssv === mssv) {
            // Cập nhật name, class, finger_id, rfid_uid
            shStu.getRange(rowIdx, 2, 1, 4)
                 .setValues([[fullname, clazz, finger_id, rfid_uid]]);

            return jsonOut_({
              result: "success",
              message: "Student updated",
              mssv,
              finger_id,
              rfid_uid
            });
          }
        }
      }

      // Thêm mới: mssv, name, class, finger_id, rfid_uid, status
      shStu.getRange(shStu.getLastRow() + 1, 1, 1, 6)
           .setValues([[mssv, fullname, clazz, finger_id, rfid_uid, "active"]]);

      return jsonOut_({
        result: "success",
        message: "Student enrolled successfully",
        mssv,
        finger_id,
        rfid_uid
      });

    } finally {
      lock.releaseLock();
    }
  } catch (err) {
    return jsonOut_({ result: "error", message: "Enroll error: " + err.message });
  }
}

// 3) DELETE: xoá một dòng theo mssv hoặc finger_id (khuyến nghị gửi cả 2 để cross-check)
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

      const data = shStu.getRange(2, 1, last - 1, 6).getValues();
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
      return jsonOut_({ result: "success", message: "Student deleted", mssv: matched.mssv, finger_id: matched.finger_id });

    } finally {
      lock.releaseLock();
    }
  } catch (err) {
    return jsonOut_({ result: "error", message: "Delete error: " + err.message });
  }
}

// 4) SEARCH + LOG: ghi Attendance_Log từ finger_id hoặc rfid_uid (1 item hoặc mảng items)
function handleSearchAndLog(body, shStu, shLog) {
  try {
    const items = Array.isArray(body) ? body : [body];

    // Build lookup map từ Students
    const { mapFingerToMSSV, mapRfidToMSSV } = buildLookups_(shStu);

    const rows = [];
    const lock = LockService.getScriptLock();
    lock.tryLock(5000);
    try {
      for (const item of items) {
        const finger_id = (item.finger_id !== undefined && item.finger_id !== null && item.finger_id !== "")
          ? String(item.finger_id).trim() : "";
        const rfid_uid = (item.rfid_uid || "").trim();
        const providedSid = (item.student_id || "").trim();
        const tsInput = (item.timestamp || "");
        const ts = tsInput ? parseDataLoose_(tsInput) : new Date();

        const sid =
          providedSid ||
          (finger_id && mapFingerToMSSV[finger_id]) ||
          (rfid_uid && mapRfidToMSSV[rfid_uid]) ||
          "UNKNOWN";

        // Không còn cột nonce, ghi 4 cột: timestamp, mssv, finger_id, rfid_uid
        rows.push([ts, sid, finger_id, rfid_uid]);
      }

      if (rows.length > 0) {
        const start = shLog.getLastRow() + 1;
        shLog.getRange(start, 1, rows.length, 4).setValues(rows);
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

  if (shStu.getLastRow() === 0) {
    shStu.getRange(1, 1, 1, 6).setValues([["mssv", "name", "class", "finger_id", "rfid_uid", "status"]]);
  }
  if (shLog.getLastRow() === 0) {
    // Đổi header Attendance_Log còn 4 cột (không còn nonce)
    shLog.getRange(1, 1, 1, 4).setValues([["timestamp", "mssv", "finger_id", "rfid_uid"]]);
    shLog.getRange("A:A").setNumberFormat("yyyy-mm-dd hh:mm:ss");
  }
  return { shStu, shLog };
}

function buildLookups_(shStu) {
  const last = shStu.getLastRow();
  const mapFingerToMSSV = {};
  const mapRfidToMSSV = {};
  if (last >= 2) {
    const stuVals = shStu.getRange(2, 1, last - 1, 6).getValues();
    for (let i = 0; i < stuVals.length; i++) {
      const sid = String(stuVals[i][0] || "").trim();
      const fid = String(stuVals[i][3] || "").trim();
      const uid = String(stuVals[i][4] || "").trim();
      if (sid) {
        if (fid) mapFingerToMSSV[fid] = sid;
        if (uid) mapRfidToMSSV[uid] = sid;
      }
    }
  }
  return { mapFingerToMSSV, mapRfidToMSSV };
}

function parseDataLoose_(s) {
  const str = String(s).trim();
  // Hỗ trợ "YYYY-MM-DD HH:mm:ss" -> "YYYY-MM-DDTHH:mm:ss"
  const isoish = str.includes(" ") ? str.replace(" ", "T") : str;
  const d = new Date(isoish);
  return isNaN(d.getTime()) ? new Date() : d;
}

function jsonOut_(obj) {
  return ContentService.createTextOutput(JSON.stringify(obj)).setMimeType(ContentService.MimeType.JSON);
}
