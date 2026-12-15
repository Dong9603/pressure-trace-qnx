"""Render the verified two-incident QNX replay as a self-contained bilingual HTML file."""
import json
import sys
from html import escape
from pathlib import Path

def both(zh,en):
    return f'<span class="zh" lang="zh-Hant">{escape(zh)}</span><span class="en" lang="en">{escape(en)}</span>'

def render(result):
    pair=result["restarted_reader_pair"]
    if not result["legacy_event_sequences_equal"]: raise ValueError("Expected a matched incident pair")
    cases=[pair["no_pulse"],pair["one_pulse"]]
    case0=cases[0]
    if any((c["event"],c["from"],c["to"])!=(case0["event"],case0["from"],case0["to"]) for c in cases):
        raise ValueError("Unaligned windows")
    ticks=list(range(case0["from"],case0["to"]+1))
    rowtext={"pressure":(both("�Ѫo���O","Oil pressure"),both("�C","Low"),both("�F��","Met")),
             "running":(both("�����B��^��","Run feedback"),both("�L","Off"),both("��","On"))}
    panels=[]
    for letter,c in zip("AB",cases):
        rows=[]
        for signal,(name,low,high) in rowtext.items():
            bits=c[signal]
            if len(bits)!=len(ticks) or set(bits)-{"0","1"}: raise ValueError("Invalid signal")
            tds=[]
            for j,val in enumerate(bits):
                state=high if val=="1" else low
                tone="threshold" if signal=="pressure" and val=="1" else ""
                label=f'<span class="reading {tone}">{state}</span>'
                if j<len(bits)-1:
                    label=f'<span class="window-only">{label}</span><span class="events-only unknown" aria-label="No recorded value">�X</span>'
                tds.append("<td>"+label+"</td>")
            rows.append('<tr><th scope="row">'+name+"</th>"+"".join(tds)+"</tr>")
        cols="".join(f'<th scope="col">{t}</th>' for t in ticks)
        panels.append('<section><h2>'+both("�ƬG "+letter,"Incident "+letter)+'</h2><table><thead><tr><th scope="col">'+
                      both("���˶���","Sample")+'</th>'+cols+'</tr></thead><tbody>'+''.join(rows)+'</tbody></table></section>')
    css="""
*{box-sizing:border-box}body{margin:0;background:#f2f4ef;color:#1c302e;font:17px/1.55 "Segoe UI","Microsoft JhengHei",sans-serif}
main{max-width:920px;margin:auto;padding:35px 22px 60px}.top{display:flex;justify-content:space-between;align-items:center;gap:12px;border-bottom:2px solid #355e52;padding-bottom:12px}
.top b{font-size:.9rem}.switch{display:inline-flex;align-items:stretch;border:1px solid #8caba0;border-radius:7px;background:#fff;overflow:hidden}
.switch input{position:absolute;clip-path:inset(100%);width:1px;height:1px}.switch label{padding:7px 12px;cursor:pointer;line-height:1.35}.switch input:checked+label{background:#18594a;color:white}.switch input:focus-visible+label{outline:3px solid #edb849;outline-offset:-3px}
h1{font-size:clamp(1.7rem,4.3vw,2.7rem);line-height:1.18;margin:24px 0 10px}p{margin:.55em 0}.lede{max-width:72ch;color:#364d47}.mode{margin:14px 0}
.cards{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:14px}section{border:1px solid #bbc9c0;background:white;border-radius:8px;padding:12px 14px}h2{font-size:1.08rem;margin:.1em 0 .55em}
table{width:100%;border-collapse:collapse;font-size:.94rem}th,td{padding:8px 3px;text-align:center;border-top:1px solid #d8e2da}th:first-child{text-align:left}th{font-weight:600}.reading{padding:3px 4px}.threshold{color:#075143;background:#cff0da;border-radius:4px;font-weight:750}.unknown{color:#5c6e65}
.conclusion{margin-top:16px;padding:12px 16px;background:#e2eee4;border-left:4px solid #317760}.foot{font-size:.87rem;color:#53665f;margin-top:16px}
.en,.events-only{display:none}body:has(#english:checked) .zh{display:none}body:has(#english:checked) .en{display:inline}
body:has(#old:checked) .window-only{display:none}body:has(#old:checked) .events-only{display:inline}
@media(max-width:680px){main{padding:16px 12px 36px}.cards{grid-template-columns:1fr}.switch label{padding:8px}.top{flex-wrap:wrap}}
"""
    lang='<label for="chinese">����</label><input type="radio" name="lang" id="english"><label for="english">English</label>'
    modes='<div class="switch mode" role="group" aria-label="Replay mode"><input id="old" name="mode" type="radio"><label for="old">'+both("�u�ݪ��A�ܤ�","State changes only")+'</label><input id="new" name="mode" type="radio" checked><label for="new">'+both("�[�ݽT�{������","Include confirmation samples")+'</label></div>'
    return ('''<!doctype html><html lang="zh-Hant"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>QNX �V �o���ƥ�^�� / Oil pressure replay</title><style>'''
            +css+'</style></head><body><main><header class="top"><b>'+both("QNX 8.0�U�o���ƥ�^��","QNX 8.0 �P Oil pump replay")+
            '</b><div class="switch" role="group" aria-label="Language"><input id="chinese" type="radio" name="lang" checked>'+lang+'</div></header><h1>'+
            both("�����e�A�o�����S���^�ɹL�H","Did pressure recover at any point before the stop?")+'</h1><p class="lede">'+
            both("�⦸����������ƥ��������b��ʪ��^���A�̫�]���O�ɺM���X�ʡC����U��������ҫ�Ū�^�������C","In both simulations the standby pump reported running. Both attempts timed out and the controller removed the drive command. Compare the records recovered after the reader restarted.")+
            '</p>'+modes+'<div class="cards">'+''.join(panels)+'</div><div class="conclusion"><span class="events-only">'+
            both("���A�ܤƬ����u�d�U�� 6 �����ˮɪ��C���C�}�鸹���ܳo�Ӫ����S�O�U���ɪ��ƭȡF�o�T�椣��ΨӧP�w�o�����S���^�ɡC",
                 "The state-change record preserves low pressure at sample 6. A dash marks a reading this version did not retain. The earlier pressure history is unknown.")+
            '</span><span class="window-only">'+both("�ƬG A ���|���o�����C�C�ƬG B �b�� 4 �����˹F�СA�U�@���S���C�C�������n�D�s��ⵧ�P�ɥX�{�o���F�ФιB��^���A�⦸�����ŦX�o�ӱ���C",
                 "All four pressure readings were low in A. In B, pressure met the threshold at sample 4 and fell below it at the next sample. The simulator requires two consecutive samples with both adequate pressure and running feedback. Neither incident met that condition.")+
            '</span></div><p class="foot">'+both("�ӷ��� QNX 8.0.0 ���������⦸����A�ƥ� E3�F�Ʀr�����˶��ǡC�o�ǰT���L�k�P�w���ӹs��y�������C",
                 "Source: event E3 in two QNX 8.0.0 virtual-machine trials. The numbers are sample indices. These signals leave the underlying component fault undetermined.")+
            '</p></main></body></html>')
if __name__=="__main__":
    folder=Path(sys.argv[1])
    result=json.loads((folder/"verified.json").read_text(encoding="utf-8"))
    (folder/"QNX-Pressure-Pulse-Replay.html").write_text(render(result),encoding="utf-8")
