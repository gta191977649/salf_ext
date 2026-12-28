// Run from the project root. See docs/opcode-audit.md for inputs and refresh instructions.
import { Workbook, SpreadsheetFile, FileBlob } from "@oai/artifact-tool";
import fs from "node:fs/promises";
import path from "node:path";
import assert from "node:assert/strict";

const [input, output, previous] = process.argv.slice(2);
if (!input || !output) throw Error("Expected audit.json, new.xlsx and optionally a previous tracker");
const data = JSON.parse(await fs.readFile(input, "utf8"));
const used = data.catalog.filter(r => r.sites);
const gaps = used.filter(r => r.batch).sort((a,b) =>
  data.batches.indexOf(a.batch) - data.batches.indexOf(b.batch) ||
  b.numbered - a.numbered || b.sites - a.sites || a.opcode.localeCompare(b.opcode));
const handlers = used.filter(r => !r.batch);
const unused = data.catalog.filter(r => !r.sites);
const commands = new Map(data.catalog.map(r => [r.opcode, r]));
const states = ["Not started", "In progress", "Blocked", "Done"];
const edits = new Map();
assert(gaps.length && handlers.length && unused.length);
if (previous) {
  if (path.resolve(previous).toLowerCase() === path.resolve(output).toLowerCase())
    throw Error("Choose a new output path to preserve the prior workbook");
  const old = await SpreadsheetFile.importXlsx(await FileBlob.load(previous));
  console.log((await old.inspect({kind:"sheet",include:"id,name",maxChars:550})).ndjson);
  const rows = old.worksheets.getItem("Gaps").getUsedRange().values;
  const cols = ["Opcode", "Status", "Owner", "Notes"].map(h => rows[0].indexOf(h));
  assert(cols.every(c => c >= 0), "Unexpected prior tracker headers");
  for (const row of rows.slice(1)) {
    const [id, status, owner, notes] = cols.map(c => row[c]);
    if (!id) continue;
    assert(!edits.has(id) && states.includes(status), "Invalid previous status or duplicate ID " + id);
    edits.set(id, {status, owner, notes});
  }
}
const wb = Workbook.create({ defaultFont: "Arial" });
const summary = wb.worksheets.add("Summary");
const ink = "#000000", gray = "#404040", rule = {style:"thin",color:"#808080"};
const font = (color=ink, bold=false, size=10) => ({name:"Arial",size,color,bold});
const col = i => String.fromCharCode(65+i);
const fmt = (s, ref) => s.getRange(ref).format;
const panel = (s, ref) => {
  const f = fmt(s, ref);
  f.fill = "#C0C0C0";
  f.font = font(ink,true);
  f.borders={bottom:rule,insideVertical:rule};
  f.horizontalAlignment = "center";
  f.verticalAlignment = "center";
  f.rowHeight = 19;
  f.wrapText = true;
};
const count = "#,##0";
const preview = [];
function table(name, headers, rows, widths, numbers, height, view) {
  const s = wb.worksheets.add(name);
  const end = rows.length+1, last = col(headers.length-1);
  assert.equal(widths.length, headers.length);
  assert(rows.every(row => row.length === headers.length));
  const full = s.getRange("A1:"+last+end);
  full.values = [headers, ...rows];
  const tbl = s.tables.add("A1:"+last+end, true, "Vcs"+name);
  tbl.style = "TableStyleLight1";
  tbl.showFilterButton = true;
  tbl.showBandedRows = false;
  s.showGridLines = true;
  full.format.font = font();
  full.format.verticalAlignment = "center";
  full.format.rowHeight = height;
  const grid={style:"thin",color:"#D9D9D9"};
  s.getRange("A2:"+last+end).format.borders = {insideHorizontal:grid,insideVertical:grid};
  for (let i=0;i<headers.length;i++) fmt(s,col(i)+"1").columnWidth = widths[i];
  for (const c of numbers) {
    const group = s.getRange(c+"2:"+c+end);
    group.setNumberFormat(count);
    group.format.horizontalAlignment = "right";
  }
  panel(s,"A1:"+last+1);
  s.freezePanes.freezeRows(1);
  s.freezePanes.freezeColumns(1);
  preview.push([name,view,rows[0][0],rows.at(-1)[0],end]);
  return s;
}
const endG = gaps.length+1, endH = handlers.length+1;
function ranges(ids) {
  if (!ids) return null;
  const spans=[];
  for (const id of ids.split(", ").map(Number)) {
    const last=spans.at(-1);
    if (last && last[1]+1===id) last[1]=id;
    else spans.push([id,id]);
  }
  return spans.map(([a,b])=>a===b?String(a):a+"–"+b).join(", ");
}
const levels = ["INFO","WARNING","ERROR","FATAL"];
function severity(s,letter,n) {
  const cells = s.getRange(letter+"2:"+letter+n);
  cells.format.horizontalAlignment="center";
  const colors=["#F2F2F2","#FFF2CC","#FCE4D6","#F4CCCC"];
  for(const [i,level] of levels.entries())
    cells.conditionalFormats.addCustom('=$'+letter+'2="'+level+'"',{fill:colors[i],font:{color:ink,bold:true}});
}
const g = table("Gaps",
  ["Opcode","Command and operands","Status","Severity","Fallback","Review Status","Owner","Batch","Segments","Sites","Resident sites","Lookup","Notes",
    "Args","First IP","Negated","VCSPC lead","Segment IDs","Category","Reason","PS2 handler","Evidence"],
  gaps.map(r => {
    const e=edits.get(r.opcode);
    assert(levels.includes(r.severity) && r.fallback && r.review_status && r.reason && r.ps2_handler);
    return [r.opcode,r.signature,e?.status || states[0],r.severity,r.fallback,r.review_status,e?.owner ?? null,r.batch,r.numbered,r.sites,r.resident,
      r.lookup,e?.notes ?? null,r.arity,r.first,r.negated,r.reference||null,ranges(r.segments),r.category,r.reason,r.ps2_handler,r.evidence];
  }),[13,46,17,16,43,24,16,24,15,12,19,22,44,11,14,14,58,117,25,64,19,45],"IJKP",32,"A1:F11");
for (const c of "BEMQRSTV") fmt(g,c+"2:"+c+endG).wrapText = true;
for (const c of "FLNOU") fmt(g,c+"2:"+c+endG).horizontalAlignment = "center";
severity(g,"D",endG);

for (const [i,r] of gaps.entries()) {
  const note = String(edits.get(r.opcode)?.notes || "");
  const lines = Math.max(Math.ceil((ranges(r.segments)||"").length/105), Math.ceil(r.signature.length/38), Math.ceil(r.reference.length/52),Math.ceil(r.reason.length/50),
    note.split("\n").reduce((n,t)=>n+Math.max(1,Math.ceil(t.length/39)),0));
  if (lines>1) fmt(g,"A"+(i+2)).rowHeight = Math.min(lines*15+2,400);
}
const status=g.getRange("C2:C"+endG);
status.dataValidation={rule:{type:"list",values:states}};
status.conditionalFormats.addCustom('=$C2="Blocked"',{font:{color:ink,bold:true}});
const h = table("Handlers",
  ["Opcode","Command and operands","Layer","Strict runs","Total hits","Review prompt","Source location","Sites",
    "Segments","Resident sites","First IP","C++ command","VCSPC lead","Variant severity","Fallback"],
  handlers.map(r=>[r.opcode,r.signature,r.layer,r.runs,r.strict,r.review||null,r.source,r.sites,r.numbered,
    r.resident,r.first,r.symbol,r.reference||null,r.scope==="Variant"?r.severity:null,r.scope==="Variant"?r.fallback:null]),[12,56,11,15,15,53,49,12,14,17,15,65,58,22,47],"DEHIJ",17,"A1:G8");
for (const c of "BFLM") fmt(h,c+"2:"+c+endH).wrapText=true;
for (const [i,r] of handlers.entries())
  if (r.signature.length>51 || r.review.length>45 || r.symbol.length>54 || r.reference.length>52)
    fmt(h,"A"+(i+2)).rowHeight=32;
const seg = table("Segments",
  ["Segment","Script label","Missing IDs","Gap sites","Used IDs","Handlers","Total sites","Start IP","Handler share"],
  data.segments.map(r=>[r.segment,r.label,r.gaps,r.gap_sites,r.types,r.mapped,r.sites,r.first,null]),
  [14,21,16,15,14,15,16,15,19],"ACDEFG",17,"A1:I11");
const pct=seg.getRange("I2:I"+(data.segments.length+1));
for (const c of "AH") fmt(seg,c+"2:"+c+(data.segments.length+1)).horizontalAlignment="center";
pct.formulas=data.segments.map((r,i)=>["=F"+(i+2)+"/E"+(i+2)]);
pct.setNumberFormat("0.0%");
const pairs = table("BySegment",
  ["Segment","Script label","Opcode","Command and operands","Sites","First IP","Batch","Severity"],
  data.pairs.map(r=>[r.segment,r.label,r.opcode,commands.get(r.opcode).signature,r.sites,r.first,commands.get(r.opcode).batch,r.severity]),
  [14,19,14,73,13,15,26,16],"AE",17,"A1:H9");
severity(pairs,"H",data.pairs.length+1);
fmt(pairs,"D2:D"+(data.pairs.length+1)).wrapText=true;
for (const c of "AF") fmt(pairs,c+"2:"+c+(data.pairs.length+1)).horizontalAlignment="center";
const u=table("Unused",["Opcode","Command and operands","Layer","Args","Source location","Lookup","VCSPC lead"],
  unused.map(r=>[r.opcode,r.signature,r.layer,r.arity,r.source||null,r.lookup,r.reference||null]),
  [12,70,15,11,49,22,65],"",17,"A1:G7");
for (const c of "BG") fmt(u,c+"2:"+ (unused.length+1)).wrapText=true;
fmt(u,"D2:D"+(unused.length+1)).horizontalAlignment="center";

summary.showGridLines=true;
const area=summary.getRange("A1:I45");
area.format.font=font();
area.format.rowHeight=17;
area.format.verticalAlignment="center";
[2.5,28,15,15,16,15,16,15,2.5].forEach((width,i)=>fmt(summary,col(i)+"1").columnWidth=width);
const write=(ref,value)=>{summary.getRange(ref).values=[[value]];};
const formula=(ref,value)=>{summary.getRange(ref).formulas=[["="+value]];};
const heading=(row,values)=>{
  const ref="B"+row+":H"+row;
  summary.getRange(ref).values=[values];
  panel(summary,ref);
};
const strong=row=>{
  const f=fmt(summary,"B"+row+":H"+row);
  f.borders={top:rule}; f.font=font(ink,true);
};
function note(row, text, emphasis=false) {
  const r=summary.getRange("B"+row+":H"+row);
  r.merge();
  r.values=[[text]];
  r.format.font=font(emphasis?ink:gray,emphasis,10);
  r.format.wrapText=true;
  r.format.rowHeight=19;
}
write("B2","VCS opcode audit");
fmt(summary,"B2").font=font(ink,true,14);
fmt(summary,"B2").rowHeight=27;
fmt(summary,"B2:H2").borders={bottom:rule};
write("B3","Summary");
fmt(summary,"B3").font=font(ink,true);
note(4,"US PS2  ·  MAIN.SCM  ·  "+data.date+"     |     "+data.segments.length+" script sections     |     "+unused.length+" unused signatures excluded");
heading(5,["Scope","Used IDs","Handlers","Missing","Mapped %","Sites","Gap sites"]);
const G=c=>"Gaps!$"+c+"$2:$"+c+"$"+endG;
const H=c=>"Handlers!$"+c+"$2:$"+c+"$"+endH;
for (const [i,scope] of ["Entire script","Resident","Numbered segments"].entries()){
  const n=i+6;
  write("B"+n,scope);
  formula("C"+n,"D"+n+"+E"+n);
  formula("D"+n,i===0?"COUNTA("+H("A")+")":'COUNTIF('+H(i===1?"J":"I")+',">0")');
  formula("E"+n,i===0?"COUNTA("+G("A")+")":'COUNTIF('+G(i===1?"K":"I")+',">0")');
  formula("F"+n,"D"+n+"/C"+n);
  formula("G"+n,i===2?"G6-G7":"SUM("+H(i===0?"H":"J")+")+H"+n);
  formula("H"+n,i===2?"H6-H7":"SUM("+G(i===0?"J":"K")+")");
}
summary.getRange("C6:H8").setNumberFormat(count);
summary.getRange("F6:F8").setNumberFormat("0.0%");
strong(6);
note(9,"A shared opcode counts once in the entire script. Sites count instructions on disc, including branches that may never run.");
heading(10,["Work queue","Missing","Unknown","In progress","Blocked","Done","Open"]);
heading(18,["Lookup route","Missing","Gap sites","In progress","Blocked","Done","Open"]);
for (const [row,values,field] of [[11,data.batches,"H"],[19,data.lookup,"L"]]){
  for (const [i,v] of values.entries()) {
    const n=row+i;
    write("B"+n,v);
    formula("C"+n,"COUNTIF("+G(field)+",B"+n+")");
    if (field==="L") formula("D"+n,"SUMIF("+G(field)+",B"+n+","+G("J")+")");
    else formula("D"+n,'COUNTIFS('+G(field)+',B'+n+','+G("L")+',"Unknown name")');
    for(const c of "EFG") formula(c+n,"COUNTIFS("+G(field)+",B"+n+","+G("C")+","+c+"$"+(row-1)+")");
    formula("H"+n,"C"+n+"-G"+n);
  }
  const total=row+values.length;
  write("B"+total,"Total");
  for (const c of "CDEFGH") formula(c+total,"SUM("+c+row+":"+c+(total-1)+")");
  summary.getRange("C"+row+":H"+total).setNumberFormat(count);
  strong(total);
}
note(17,"Batches count each ID once. JER_A3 comes first, followed by new IDs in PHI_A1. Widely shared means 10 or more numbered segments.");
note(23,"An SA name match suggests a place to look. Verify the operands and behavior. VCSPC leads marked as stubs lack a full implementation.");
heading(24,["Handler evidence","Handlers","Seen IDs","Unseen","Flagged","Sites","Executions"]);
for (const [i,v] of ["VM","HOST"].entries()){
  const n=i+25;
  write("B"+n,v);
  formula("C"+n,"COUNTIF("+H("C")+",B"+n+")");
  formula("D"+n,'COUNTIFS('+H("C")+',B'+n+','+H("D")+',">0")');
  formula("E"+n,"C"+n+"-D"+n);
  formula("F"+n,'COUNTIFS('+H("C")+',B'+n+','+H("F")+',"?*")');
  formula("G"+n,"SUMIF("+H("C")+",B"+n+","+H("H")+")");
  formula("H"+n,"SUMIF("+H("C")+",B"+n+","+H("E")+")");
}
write("B27","Total");
for(const c of "CDEFGH") formula(c+"27","SUM("+c+"25:"+c+"26)");
summary.getRange("C25:H27").setNumberFormat(count);
strong(27);
note(28,"Seen IDs ran at least once in the strict traces. Executions include repeats. Flagged IDs have review prompts in Handlers.");
note(29,"Traces and source matches do not prove full behavior. Use Segments for direct gaps and filter BySegment for the individual commands.");
note(30,"Edit Status, Owner and Notes in Gaps. Marking an ID Done lowers the open count. Rescan to update handler coverage.",true);
note(31,"Evidence     "+(data.evidence.join("   ·   ") || "No strict run supplied"));
note(32,"SCM SHA-256     "+data.scm);
if(data.asi) note(33,"ASI SHA-256        "+data.asi);
note(34,"Segment −1 contains resident code. A numbered section can be a mission, an initialization script or a side activity.");
fmt(summary,"A1").rowHeight=8;
heading(36,["Severity","Missing IDs","Gap sites","Resident sites","Numbered sites","Negated","Open"]);
for (const [i,level] of levels.entries()) {
  const n=37+i;
  write("B"+n,level);
  formula("C"+n,"COUNTIF("+G("D")+",B"+n+")");
  for (const [out,field] of [["D","J"],["E","K"],["G","P"]])
    formula(out+n,"SUMIF("+G("D")+",B"+n+","+G(field)+")");
  formula("F"+n,"D"+n+"-E"+n);
  formula("H"+n,'C'+n+'-COUNTIFS('+G("D")+',B'+n+','+G("C")+',"Done")');
}
fmt(summary,"B36").rowHeight=31;
write("B41","Total");
for(const c of "CDEFGH") formula(c+"41","SUM("+c+"37:"+c+"40)");
summary.getRange("C37:H41").setNumberFormat(count);
strong(41);
note(42,"INFO consumes inputs only. WARNING continues with the fallback listed in Gaps. Both remain visible in the opcode trace.");
note(43,"ERROR can suspend an independent worker. Protected scripts stop. FATAL preserves the fault site for inspection.");
note(44,"Strict tests reject every unsupported call. Static review does not certify mission completion or the accuracy of an effect.");
note(45,"The PS2 handler column gives the SLUS-21590 address. Evidence records observed signals. Unresolved effects stay protected.");

const dir=path.dirname(output);
await fs.mkdir(dir,{recursive:true});
const temp=path.join(path.dirname(input),"checks");
await fs.mkdir(temp,{recursive:true});
const sum=(list,key)=>list.reduce((n,r)=>n+r[key],0);
const done=gaps.filter(r=>edits.get(r.opcode)?.status==="Done").length;
const tests={C41:gaps.length,D41:sum(gaps,"sites"),G41:sum(gaps,"negated"),H41:gaps.length-done,C6:used.length,D6:handlers.length,E6:gaps.length,G6:sum(used,"sites"),H6:sum(gaps,"sites"),
  E7:gaps.filter(r=>r.resident).length,E8:gaps.filter(r=>r.numbered).length,C16:gaps.length,G16:done,
  H16:gaps.length-done,H22:gaps.length-done,D22:sum(gaps,"sites"),C27:handlers.length,D27:handlers.filter(r=>r.strict).length,
  F27:handlers.filter(r=>r.review).length,G27:sum(handlers,"sites"),H27:sum(handlers,"strict")};
function check(book) {
  const s=book.worksheets.getItem("Summary");
  for (const [ref,want] of Object.entries(tests)) {
    const got=s.getRange(ref).values[0][0];
    assert.equal(got,want,ref+" got "+got+" expected "+want);
  }
  const updated=book.worksheets.getItem("Gaps").getRange("A2:V"+endG).values;
  assert.equal(new Set(updated.map(r=>r[0])).size,gaps.length);
  for (const row of updated) {
    const entry=commands.get(row[0]);
    assert.deepEqual([row[3],row[4],row[5],row[19],row[20],row[21]],
      [entry.severity,entry.fallback,entry.review_status,entry.reason,entry.ps2_handler,entry.evidence]);
    const before=edits.get(row[0]);
    if (before) assert.deepEqual([row[2],row[6]??null,row[12]??null],
      [before.status,before.owner??null,before.notes??null]);
  }
  for (const [name,,first,last,end] of preview) {
    const tab=book.worksheets.getItem(name);
    assert.equal(tab.getRange("A2").values[0][0],first);
    assert.equal(tab.getRange("A"+end).values[0][0],last);
  }
}
wb.recalculate();
check(wb);
const blob=await SpreadsheetFile.exportXlsx(wb);
const candidate=path.join(temp,"candidate.xlsx");
await blob.save(candidate);
const restored=await SpreadsheetFile.importXlsx(await FileBlob.load(candidate));
restored.recalculate();
check(restored);
const report=await restored.inspect({kind:"table",range:"Summary!B5:H8",include:"values,formulas",tableMaxRows:4,tableMaxCols:7});
console.log(report.ndjson.slice(0,480));
const errors=await restored.inspect({kind:"match",searchTerm:"#REF!|#DIV/0!|#VALUE!|#NAME\\?|#N/A|#NUM!|#NULL!|#SPILL!|#CALC!",options:{useRegex:true,maxResults:20}});
console.log(errors.ndjson.slice(0,360));
for(const [sheetName,range] of [["Summary","A1:I45"],...preview]) {
  const shot=await wb.render({sheetName,range,scale:1,format:"png"});
  await fs.writeFile(path.join(temp,sheetName+".png"),new Uint8Array(await shot.arrayBuffer()));
}
const firstState=restored.worksheets.getItem("Gaps").getRange("C2");
const closed=firstState.values[0][0]==="Done";
firstState.values=[[closed?"In progress":"Done"]];
restored.recalculate();
for (const cell of ["H16","H22","H41"]) assert.equal(restored.worksheets.getItem("Summary").getRange(cell).values[0][0],tests.H16+(closed?1:-1));
await fs.copyFile(candidate, output, fs.constants.COPYFILE_EXCL);
console.log("Checked six sheets, source totals, round trip and live status changes. Saved",output);
