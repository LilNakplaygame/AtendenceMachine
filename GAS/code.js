const SHEET_ID = "1_lJBTX_g_o_DDWeNj7JENBWlcvu3eYa9jFqKgj0E3oU";
const STUDENTS_SHEET = "Students";
const LOG_SHEET = "Attendance_Log";

function cellToString(v) {
  return (v === null || v === undefined) ? "" : String(v).trim();
}

function doPost(e) {
  try {
    const body = JSON.parse(e.postData.contents);
    const { shStu, shLog } = ensureSheetsAndHeaders_();

    if (!Array.isArray(body)) {
      const type = String(body.type || "").toLowerCase();
      if (type === "list")   return handleList(shStu);
      if (type === "enroll") return handleEnroll(body, shStu);
      if (type === "delete") return handleDelete(body, shStu);
      if (type === "update") return handleUpdate(body, shStu);   
      if (type === "search") return handleSearchAndLog(body, shStu, shLog);
    }

    // Backward-compat: nếu gửi mảng -> batch search + log
    return handleSearchAndLog(body, shStu, shLog);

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
    mssv:      cellToString(r[0]),
    name:      cellToString(r[1]),
    class:     cellToString(r[2]),
    finger_id: cellToString(r[3]),  // giữ được "0"
    rfid_uid:  cellToString(r[4]),
  }));
  return jsonOut_(out);
}


// 2) ENROLL: thêm/cập nhật sinh viên (KHÔNG ghi status)
function handleEnroll(body, shStu) {
  try {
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
        // Đọc 5 cột
        const rows = shStu.getRange(2, 1, last - 1, 5).getValues();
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

      // Thêm mới: 5 cột, KHÔNG status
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
        const rowMssv   = String(row[0] || "").trim();
        const rowFinger = String(row[3] || "").trim();

        const mssvOk   = mssv      ? (rowMssv === mssv)       : true;
        const fingerOk = finger_id ? (rowFinger === finger_id): true;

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
      lock.releaseLock();
    }
  } catch (err) {
    return jsonOut_({ result: "error", message: "Delete error: " + err.message });
  }
}

function handleUpdate(body, shStu) {
  try {
    const mssv     = (body.mssv || "").trim();
    const fullname = (body.fullname || body.name || "").trim();
    const clazz    = (body.clazz || body.class || "").trim();

    if (!mssv || !fullname || !clazz) {
      return jsonOut_({
        result: "error",
        message: "Missing required fields: mssv, fullname/name, class/clazz"
      });
    }

    const lock = LockService.getScriptLock();
    lock.tryLock(5000);
    try {
      const last = shStu.getLastRow();
      if (last < 2) {
        return jsonOut_({
          result: "error",
          message: "Students sheet is empty"
        });
      }

      // Đọc 5 cột: mssv, name, class, finger_id, rfid_uid
      const data = shStu.getRange(2, 1, last - 1, 5).getValues();
      let targetRow = -1;

      for (let i = 0; i < data.length; i++) {
        const rowMssv = String(data[i][0] || "").trim();
        if (rowMssv === mssv) {
          targetRow = 2 + i;
          break;
        }
      }

      if (targetRow === -1) {
        return jsonOut_({
          result: "error",
          message: "Student not found"
        });
      }

      // Cập nhật lại name & class (cột 2 và 3), giữ nguyên finger_id + rfid_uid
      shStu.getRange(targetRow, 2, 1, 2)
           .setValues([[fullname, clazz]]);

      return jsonOut_({
        result: "success",
        message: "Student updated",
        mssv,
        fullname,
        clazz
      });

    } finally {
      lock.releaseLock();
    }

  } catch (err) {
    return jsonOut_({
      result: "error",
      message: "Update error: " + err.message
    });
  }
}

function handleSearchAndLog(body, shStu, shLog) {
  try {
    // Có thể nhận 1 object hoặc array
    const items = Array.isArray(body) ? body : [body];

    const { mapFinger, mapRfid, mapMssv } = buildLookups_(shStu);

    const rows = [];
    const lock = LockService.getScriptLock();
    lock.tryLock(5000);

    try {
      for (const item of items) {
        // ===== 1) Chuẩn hóa finger_id / rfid_uid theo format mới =====
        const sort = String(item.sort || "").toLowerCase();

        let fingerId = "";
        let rfidUid  = "";

        if (sort === "fingerprint" || sort === "finger") {
          // ESP: {"sort":"fingerprint","id":0} hoặc {"sort":"finger","finger_id":0}
          if (item.finger_id !== undefined && item.finger_id !== null && item.finger_id !== "") {
            fingerId = String(item.finger_id).trim();
          } else if (item.id !== undefined && item.id !== null && item.id !== "") {
            fingerId = String(item.id).trim();
          }
        } else if (sort === "rfid") {
          // ESP: {"sort":"rfid","uid":"ECCC4BA0"} hoặc {"rfid_uid":"..."}
          rfidUid = String(item.rfid_uid || item.uid || "").trim();
        } else {
          // Backward-compat: format cũ
          fingerId = String(item.finger_id || item.id || "").trim();
          rfidUid  = String(item.rfid_uid  || item.uid || "").trim();
        }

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

        // ===== 3) Map sang mssv + name =====
        let mssv = "UNKNOWN";
        let name = "";

        const providedSid = String(item.student_id || item.mssv || "").trim();

        if (providedSid) {
          mssv = providedSid;
          if (mapMssv[mssv]) {
            name = mapMssv[mssv].name;
          }
        } else if (fingerId && mapFinger[fingerId]) {
          mssv = mapFinger[fingerId].mssv;
          name = mapFinger[fingerId].name;
        } else if (rfidUid && mapRfid[rfidUid]) {
          mssv = mapRfid[rfidUid].mssv;
          name = mapRfid[rfidUid].name;
        }

        // ===== 4) Ghi vào Attendance_Log: timestamp, mssv, name, finger_id, rfid_uid =====
        rows.push([ts, mssv, name, fingerId, rfidUid]);
      }

      if (rows.length > 0) {
        const start = shLog.getLastRow() + 1;
        shLog.getRange(start, 1, rows.length, 5).setValues(rows);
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

function buildLookups_(shStu) {
  const last = shStu.getLastRow();
  const mapFinger = {};
  const mapRfid   = {};
  const mapMssv   = {};

  if (last >= 2) {
    // mssv, name, class, finger_id, rfid_uid
    const stuVals = shStu.getRange(2, 1, last - 1, 5).getValues();
    for (let i = 0; i < stuVals.length; i++) {
      const sid   = cellToString(stuVals[i][0]);
      const name  = cellToString(stuVals[i][1]);
      const fid   = cellToString(stuVals[i][3]);  // <== KHÔNG còn "|| ''"
      const uid   = cellToString(stuVals[i][4]);

      if (!sid) continue;

      const info = { mssv: sid, name: name };

      mapMssv[sid] = info;
      if (fid !== "") mapFinger[fid] = info;  // "0" vẫn OK
      if (uid !== "") mapRfid[uid]   = info;
    }
  }
  return { mapFinger, mapRfid, mapMssv };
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
