function doPost(e)
{
  try
  {
    const SHEET_ID = "1_lJBTX_g_o_DDWeNj7JENBWlcvu3eYa9jFqKgj0E3oU";
    const STUDENTS_SHEET = "Students";
    const LOG_SHEET = "Attendance_Log";
    const NONCE_TIMEOUT = 24 * 3600 * 1000;
    const body = JSON.parse(e.postData.contents);
    const items = Array.isArray(body) ? body : [body];
    const ss = SpreadsheetApp.openById(SHEET_ID);
    const shStu = ss.getSheetByName(STUDENTS_SHEET) || ss.insertSheet(STUDENTS_SHEET);
    const shLog = ss.getSheetByName(LOG_SHEET) || ss.insertSheet(LOG_SHEET);
    if(shStu.getLastRow() === 0)
    {
      shStu.getRange(1, 1, 1, 6).setValues([["mssv", "name", "class", "finger_id", "rfid_uid", "status"]]);
    }
    if(shLog.getLastRow() === 0)
    {
      shLog.getRange(1,1,1,5).setValues([["timestamp", "mssv", "finger_id", "rfid_uid", "nonce"]]);
      shLog.getRange("A:A").setNumberFormat("yyyy-mm-dd hh:mm:ss");
    }
    const stuVals = shStu.getDataRange().getValues();
    const mapFingerToMSSV = {};
    const mapRfidToMSSV = {};
    for(let i = 1; i < stuVals.length; i++)
    {
      const sid = String(stuVals[i][0] || "").trim();
      const fid = String(stuVals[i][3] || "").trim();
      const uid = String(stuVals[i][4] || "").trim();
      if(sid)
      {
        if(fid) 
        {
          mapFingerToMSSV[fid] = sid;
        }
        if(uid)
        {
          mapRfidToMSSV[uid] = sid;
        }
      }
    }
    const props = PropertiesService.getScriptProperties();
    const nowMs = Date.now();
    const rows = [];
    for(const item of items)
    {
      const finger_id = (item.finger_id !== undefined && item.finger_id !== null && item.finger_id !== "") ? String(item.finger_id).trim(): "";
      const rfid_uid = (item.rfid_uid || "").trim();
      const providedSid = (item.student_id || "").trim();
      const nonce = (item.nonce || Utilities.getUuid());
      const tsInput = (item.timestamp || "");
      const k = "nonce_" + nonce;
      if(props.getProperty(k)) continue;
      props.setProperty(k, String(nowMs));
      const ts = tsInput ? parseDataLoose_(tsInput) : new Date();
      const sid = providedSid || (finger_id && mapFingerToMSSV[finger_id]) || (rfid_uid && mapRfidToMSSV[rfid_uid]) || "UNKNOWN";
      rows.push([ts, sid, finger_id, rfid_uid,nonce]);
    }
    if(rows.length > 0)
    {
      const start = shLog.getLastRow() + 1;
      shLog.getRange(start, 1, rows.length, rows[0].length).setValues(rows);
    }
    cleanupNonces_(props, nowMs- NONCE_TIMEOUT);
    return ContentService.createTextOutput(JSON.stringify({result: "success", appended: rows.length})).setMimeType(ContentService.MimeType.JSON);
  } 
  catch (error)
  {
    return ContentService.createTextOutput(JSON.stringify({result: "error", message: error.message})).setMimeType(ContentService.MimeType.JSON);
  }
}

function parseDataLoose_(s)
{
  const iso = String(s).replace("", "T");
  const d = new Date(iso);
  return isNaN(d.getTime()) ? new Date() : d
}

function cleanupNonces_(props, minMs)
{
  const all = props.getProperties();
  for(const k in all)
  {
    if(!k.startsWith("nonce_"))
    {
      continue;
    }
    const t = Number(all[k]);
    if(!isNaN(t) && t < minMs) 
    {
      props.deleteProperty(k); 
    }
  }
}

// Handle different request types for better organization
function handleEnroll(body, shStu) {
  try {
    const mssv = (body.mssv || "").trim();
    const fullname = (body.fullname || "").trim();
    const clazz = (body.class || "").trim();
    const finger_id = body.finger_id;
    
    if (!mssv || !fullname || !clazz || finger_id === undefined) {
      return ContentService.createTextOutput(JSON.stringify({
        result: "error",
        message: "Missing required fields: mssv, fullname, class, finger_id"
      })).setMimeType(ContentService.MimeType.JSON);
    }
    
    // Check if student already exists
    const stuVals = shStu.getDataRange().getValues();
    for(let i = 1; i < stuVals.length; i++) {
      if (String(stuVals[i][0]).trim() === mssv) {
        // Update existing student
        shStu.getRange(i + 1, 2, 1, 3).setValues([[fullname, clazz, finger_id]]);
        return ContentService.createTextOutput(JSON.stringify({
          result: "success",
          message: "Student updated",
          mssv: mssv,
          finger_id: finger_id
        })).setMimeType(ContentService.MimeType.JSON);
      }
    }
    
    // Add new student
    const newRow = [mssv, fullname, clazz, finger_id, "", "active"];
    shStu.getRange(shStu.getLastRow() + 1, 1, 1, 6).setValues([newRow]);
    
    return ContentService.createTextOutput(JSON.stringify({
      result: "success",
      message: "Student enrolled successfully",
      mssv: mssv,
      finger_id: finger_id
    })).setMimeType(ContentService.MimeType.JSON);
    
  } catch (error) {
    return ContentService.createTextOutput(JSON.stringify({
      result: "error",
      message: "Enroll error: " + error.message
    })).setMimeType(ContentService.MimeType.JSON);
  }
}

function handleSearchAndLog(body, shStu, shLog) {
  try {
    const items = Array.isArray(body) ? body : [body];
    
    // Build lookup maps
    const stuVals = shStu.getDataRange().getValues();
    const mapFingerToMSSV = {};
    const mapRfidToMSSV = {};
    
    for(let i = 1; i < stuVals.length; i++) {
      const sid = String(stuVals[i][0] || "").trim();
      const fid = String(stuVals[i][3] || "").trim();
      const uid = String(stuVals[i][4] || "").trim();
      if(sid) {
        if(fid) mapFingerToMSSV[fid] = sid;
        if(uid) mapRfidToMSSV[uid] = sid;
      }
    }
    
    const props = PropertiesService.getScriptProperties();
    const nowMs = Date.now();
    const rows = [];
    
    for(const item of items) {
      const finger_id = (item.finger_id !== undefined && item.finger_id !== null && item.finger_id !== "") ? String(item.finger_id).trim(): "";
      const rfid_uid = (item.rfid_uid || "").trim();
      const providedSid = (item.student_id || "").trim();
      const nonce = (item.nonce || Utilities.getUuid());
      const tsInput = (item.timestamp || "");
      
      const k = "nonce_" + nonce;
      if(props.getProperty(k)) continue;
      props.setProperty(k, String(nowMs));
      
      const ts = tsInput ? parseDataLoose_(tsInput) : new Date();
      const sid = providedSid || (finger_id && mapFingerToMSSV[finger_id]) || (rfid_uid && mapRfidToMSSV[rfid_uid]) || "UNKNOWN";
      rows.push([ts, sid, finger_id, rfid_uid, nonce]);
    }
    
    if(rows.length > 0) {
      const start = shLog.getLastRow() + 1;
      shLog.getRange(start, 1, rows.length, rows[0].length).setValues(rows);
    }
    
    cleanupNonces_(props, nowMs - NONCE_TIMEOUT);
    
    return ContentService.createTextOutput(JSON.stringify({
      result: "success", 
      appended: rows.length
    })).setMimeType(ContentService.MimeType.JSON);
    
  } catch (error) {
    return ContentService.createTextOutput(JSON.stringify({
      result: "error",
      message: "Search error: " + error.message
    })).setMimeType(ContentService.MimeType.JSON);
  }
}