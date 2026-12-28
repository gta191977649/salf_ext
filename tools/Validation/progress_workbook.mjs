// Classic Excel scorecard. The JSON journal, not the exported cells, owns history.
import assert from 'node:assert/strict';
import fs from 'node:fs/promises';
import path from 'node:path';
import {Workbook, SpreadsheetFile, FileBlob} from '@oai/artifact-tool';

const data = JSON.parse(await fs.readFile('current.json', 'utf8'));
const journal = (await fs.readFile('history.jsonl', 'utf8')).trim().split(/\r?\n/).map(row => JSON.parse(row));
const s = data.snapshot;
assert.deepEqual(s, journal.at(-1));
const wb = Workbook.create({defaultFont:'Arial'});
const dashboard = wb.worksheets.add('Dashboard');
const letter = i => String.fromCharCode(65+i);
const percent = '0.0%';
const font = (bold=false, color='#151515', size=10) => ({name:'Arial', size, bold, color});
const header = range => {
  range.format.fill = '#D4D4D4';
  range.format.font = font(true);
  range.format.rowHeight = 22;
  range.format.horizontalAlignment = 'center';
  range.format.verticalAlignment = 'center';
  range.format.borders = {bottom:{style:'thin',color:'#787878'}};
};
const yes = value => value ? 'Yes' : 'No';
const views = [['Dashboard','A1:I29']];
const tables = [];
function table(name, headers, rows, widths, percents='', view='A1:G7') {
  assert.equal(widths.length, headers.length);
  assert(rows.length && rows.every(row => row.length === headers.length));
  const sheet = wb.worksheets.add(name);
  const ref = 'A1:' + letter(headers.length-1) + (rows.length+1);
  const range = sheet.getRange(ref);
  range.values = [headers,...rows];
  const t = sheet.tables.add(ref, true, 'Track' + name.replaceAll(' ',''));
  t.style = 'TableStyleLight1';
  t.showFilterButton = true;
  t.showBandedRows = false;
  range.format.font = font();
  range.format.rowHeight = 17;
  range.format.verticalAlignment = 'center';
  widths.forEach((w,i) => { sheet.getRange(letter(i)+'1').format.columnWidth = w; });
  header(sheet.getRange('A1:'+letter(headers.length-1)+'1'));
  for (const c of percents) sheet.getRange(c+'2:'+c+(rows.length+1)).setNumberFormat(percent);
  sheet.freezePanes.freezeRows(1);
  sheet.freezePanes.freezeColumns(1);
  views.push([name,view]);
  tables.push([name,rows]);
  return sheet;
}

for (const [name,list] of [['Missions',data.story],['Side Missions',data.side]]) {
  const sheet = table(name,['ID','Segment','Thread','Stage','Current','Best','Strict pass','Next step',
                            'Direct gaps','Shared gaps','Fatal gaps','Instructions','Missing opcodes','Review evidence'],
    list.map(r=>[r.key,r.segment,r.label,r.status,r.score/100,r.best/100,yes(r.passed),r.action,
                 r.direct,r.shared,r.fatal,r.instructions,r.gaps.join(' '),r.evidence]),
    [15,13,17,24,13,12,15,17,16,17,15,17,63,46],'EF','A1:K8');
  sheet.getRange('M2:M'+(list.length+1)).format.wrapText=true;
  list.forEach((r,i)=>{
    if (r.gaps.length>11) sheet.getRange('M'+(i+2)).format.rowHeight=16*Math.ceil(r.gaps.length/10);
  });
}
const sorted = [...data.opcodes].sort((a,b)=>Number(b.layer==='Missing')-Number(a.layer==='Missing') ||
  b.missions.length-a.missions.length || b.sites-a.sites || a.code.localeCompare(b.code));
const opcodeStatus = {Missing:'Missing', VM:'Implemented', HOST:'Implemented (SA)'};
const ops = table('Opcodes',['Opcode','Status','Command','Policy','Severity','Story impact','Sites','Affected missions','Source','Policy reason'],
  sorted.map(r=>['0x'+r.code,opcodeStatus[r.layer],r.command,r.scope,r.severity,r.missions.length,r.sites,r.missions.join(' '),r.source,r.reason]),
  [14,23,54,14,14,18,11,50,49,68],'','A1:G9');
// Missing commands are sorted first. Keep the classic white cells and color only the status text.
const missingCount = sorted.length - s.bound;
if (missingCount) ops.getRange('B2:B'+(missingCount+1)).format.font=font(false,'#CC0000');
if (s.bound) ops.getRange('B'+(missingCount+2)+':B'+(sorted.length+1)).format.font=font(false,'#0000CC');
ops.getRange('H2:J'+(sorted.length+1)).format.wrapText=true;
sorted.forEach((r,i)=>{
  const height = Math.max(Math.ceil(r.missions.length/5),Math.ceil(r.reason.length/59),Math.ceil(r.source.length/41));
  if(height>1) ops.getRange('H'+(i+2)).format.rowHeight=height*16;
});
for (const [title,list] of [['Assets',data.assets],['Audio',data.audio]]) {
  const sheet = table(title,['Check','Passed','Total','Coverage','Method','Details'],
    list.map(r=>[r.name,r.passed,r.total,null,r.method,r.details]),[23,13,13,15,25,75],'D','A1:F'+(list.length+1));
  sheet.getRange('D2:D'+(list.length+1)).formulas=list.map((_,i)=>['=B'+(i+2)+'/C'+(i+2)]);
  sheet.getRange('F2:F'+(list.length+1)).format.wrapText=true;
  list.forEach((r,i)=>{if(r.details.length>65) sheet.getRange('F'+(i+2)).format.rowHeight=16*Math.ceil(r.details.length/65);});
}
table('Vehicles',['VCS ID','SA slot','Model','Texture','Type','DFF','TXD','Pair ready'],
  data.vehicles.map(r=>[r.id,r.slot,r.model,r.texture,r.type,yes(r.dff),yes(r.txd),yes(r.ready)]),
  [13,13,18,18,16,12,12,16],'','A1:H8');
table('Cutscenes',['Scene','Area','Frames','Actors','Packaged','Natural now','Skip now','Natural ever','Skip ever'],
  data.scenes.map(r=>[r.key,r.area,r.frames,r.actors,yes(r.converted),yes(r.natural),yes(r.skipped),yes(r.ever),yes(r.everSkipped)]),
  [15,12,13,12,16,18,14,18,15],'','A1:I8');
const problems = data.issues.length ? data.issues.map(r=>[r.type,r.key,r.detail]) : [['None','','No recorded problems or retests']];
const issues = table('Regressions',['Classification','Check / ID','Evidence'],problems,[23,25,93],'','A1:C7');
issues.getRange('C2:C'+(problems.length+1)).format.wrapText=true;
problems.forEach((r,i)=>{if(r[2].length>80) issues.getRange('C'+(i+2)).format.rowHeight=16*Math.ceil(r[2].length/80);});
table('History',['Change (UTC)','ASI build','Overall','Strict now','Strict ever','Run now','Best run','Bound','Used','Natural now',
                 'Natural ever','Blockers','Fatal gaps',...data.modules.map(m=>m.name),'Full ASI SHA-256','MAIN.SCM SHA-256'],
  journal.toReversed().map(h=>[h.utc.slice(0,19).replace('T',' '),h.version.slice(0,12),h.overall,h.current.passed.length,
    h.ever.passed.length,h.current.consecutive,h.ever.consecutive,h.bound,h.used,h.current.natural.length,h.ever.natural.length,
    h.blockers,h.fatal,...data.modules.map(m=>h.scores[m.name]),...h.version.split(':')]),
  [24,19,13,16,16,14,14,12,12,18,18,14,15,...data.modules.map(m=>m.name.length+8),78,78],'CNOPQRSTUVWX','A1:I5');

const at = ref => dashboard.getRange(ref);
const line = (row,text,bold=false,size=10) => {
  const r=at('B'+row+':H'+row);
  r.merge();
  r.values=[[text]];
  r.format.font=font(bold,bold?'#131313':'#404040',size);
  r.format.rowHeight=21;
};
dashboard.showGridLines=false;
at('A1:I29').format.font=font();
at('A1:I29').format.verticalAlignment='center';
[2,30,15,15,15,16,16,22,2].forEach((width,i)=>{at(letter(i)+'1').format.columnWidth=width;});
line(2,'SALF VCS   |   Project progress',true,14);
line(3,'ASI  '+s.version.slice(0,12)+'     /     MAIN.SCM  '+s.version.split(':')[1].slice(0,12)+'     /     Last change  '+s.utc.slice(0,19).replace('T',' ')+' UTC');
at('B5:H5').values=[['Weighted progress','Story pass','Strict now','Bound ops','Blockers','Fatal gaps','Fresh run']];
header(at('B5:H5'));
const nm=data.story.length+1, ns=data.side.length+1, no=data.opcodes.length+1, ni=problems.length+1;
at('B6:G6').formulas=[['=SUM(E12:E22)','=D6/ROWS(Missions!A2:A'+nm+')','=COUNTIF(Missions!G2:G'+nm+',"Yes")',
  '=1-COUNTIF(Opcodes!B2:B'+no+',"Missing")/ROWS(Opcodes!B2:B'+no+')',
  '=COUNTIF(Regressions!A2:A'+ni+',"Runtime stop")+COUNTIF(Regressions!A2:A'+ni+',"Offline failure")',
  '=COUNTIFS(Opcodes!B2:B'+no+',"Missing",Opcodes!E2:E'+no+',"FATAL")']];
at('H6').values=[[s.current.consecutive]];
at('B6:C6').setNumberFormat(percent);
at('E6').setNumberFormat(percent);
at('B6:H6').format.font=font(true,'#102F55',14);
at('B6:H6').format.horizontalAlignment='center';
at('B6:H6').format.rowHeight=26;
line(8,'Historical evidence     '+s.ever.passed.length+' / '+data.story.length+' strict passes      |      '+s.ever.consecutive+
  ' consecutive from a new game      |      '+s.ever.natural.length+' / '+data.scenes.length+' natural scene endings',true);
line(9,'Current build     '+s.current.natural.length+' natural endings      |      '+s.bound+' / '+s.used+' distinct opcodes bound      |      '+
  data.issues.filter(r=>r.type==='Retest').length+' pending retests');
at('B11:H11').values=[['Module','Weight','Current','Weighted','Peak','Evidence','']];
at('G11:H11').merge();
header(at('B11:H11'));
data.modules.forEach((m,i)=>{
  const n=i+12;
  at('B'+n+':F'+n).values=[[m.name,m.weight,m.score,null,m.peak]];
  at('E'+n).formulas=[['=C'+n+'*D'+n]];
  at('G'+n+':H'+n).merge();
  at('G'+n).values=[[m.basis]];
});
at('D12').formulas=[['=AVERAGE(Missions!E2:E'+nm+')']];
at('D17').formulas=[["=AVERAGE('Side Missions'!E2:E"+ns+")"]];
at('C12:F23').setNumberFormat(percent);
at('C12:C22').format.font=font(false,'#153B7A');
at('B12:H22').format.rowHeight=28;
at('G12:H22').format.wrapText=true;
at('B12:H22').format.borders={insideHorizontal:{style:'thin',color:'#D4D4D4'}};
at('B23').values=[['Total']];
at('C23').formulas=[['=SUM(C12:C22)']];
at('E23').formulas=[['=SUM(E12:E22)']];
header(at('B23:H23'));
line(25,'Strict passes require the same ASI and script. A pending retest is not a failure. Fatal gaps indicate risk, not observed stops.');
line(26,'Static checks earn up to half credit in capped modules. Peak is the best recorded module score. See docs/progress.md for the rubric.');
line(27,'Run ninja progress from the project root to refresh. Enter durable review evidence in build/progress/reviews.json.');
line(28,'The workbook is regenerated. Changes to weights here only affect this copy.');

function check(book) {
  const labels=book.worksheets.getItem('Opcodes').getRange('A1:C'+no).values;
  assert.deepEqual(labels[0],['Opcode','Status','Command']);
  sorted.forEach((r,i)=>{
    assert(Object.hasOwn(opcodeStatus,r.layer));
    assert.deepEqual(labels[i+1],['0x'+r.code,opcodeStatus[r.layer],r.command]);
  });
  const d=book.worksheets.getItem('Dashboard');
  for(const [ref,expected] of Object.entries({B6:s.overall,C6:s.current.passed.length/data.story.length,
    D6:s.current.passed.length,E6:s.bound/s.used,F6:s.blockers,G6:s.fatal,H6:s.current.consecutive,C23:1})) {
    const value=d.getRange(ref).values[0][0];
    assert(typeof value==='number' && Math.abs(value-expected)<1e-8, ref+' got '+value+' expected '+expected);
  }
  for(const [name,rows] of tables) {
    const tab=book.worksheets.getItem(name);
    assert.equal(tab.getRange('A2').values[0][0],rows[0][0]);
    assert.equal(tab.getRange('A'+(rows.length+1)).values[0][0],rows.at(-1)[0]);
  }
}
wb.recalculate();
check(wb);
const output=process.argv[2];
await (await SpreadsheetFile.exportXlsx(wb)).save(output);
const restored=await SpreadsheetFile.importXlsx(await FileBlob.load(output));
restored.recalculate();
check(restored);
const report=await restored.inspect({kind:'table',range:'Dashboard!B5:H6',include:'values,formulas',tableMaxRows:2,tableMaxCols:7});
assert(report.ndjson);
const changed=restored.worksheets.getItem('Dashboard');
changed.getRange('C12').values=[[0]];
restored.recalculate();
assert(Math.abs(changed.getRange('B6').values[0][0]-(s.overall-data.modules[0].weight*data.modules[0].score))<1e-8);
if(process.env.VCS_PROGRESS_PREVIEW) {
  for(const [sheetName,range] of views) {
    const shot=await wb.render({sheetName,range,scale:1,format:'png'});
    await fs.writeFile(path.join(process.env.VCS_PROGRESS_PREVIEW,sheetName+'.png'),new Uint8Array(await shot.arrayBuffer()));
  }
}
console.log('Verified ten sheets, dashboard totals and weight recalculation.');
