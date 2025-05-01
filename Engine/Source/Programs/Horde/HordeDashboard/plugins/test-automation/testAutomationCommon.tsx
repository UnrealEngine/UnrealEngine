import { mergeStyles, mergeStyleSets } from "@fluentui/react";
import { TestSessionResult } from "./testData";
import dashboard, { StatusColor } from "horde/backend/Dashboard";

const styles = mergeStyleSets({

   stripes: {
      backgroundImage: 'repeating-linear-gradient(-45deg, rgba(255, 255, 255, .2) 25%, transparent 25%, transparent 50%, rgba(255, 255, 255, .2) 50%, rgba(255, 255, 255, .2) 75%, transparent 75%, transparent)',
   }

});

export type StatusBarStack = {
   value: number,
   title?: string,
   titleValue?: number,
   color?: string,
   onClick?: () => void,
   stripes?: boolean,

}

export const StatusBar = (stack: StatusBarStack[], width: number, height: number, basecolor?: string, style?: any): JSX.Element => {

   stack = stack.filter(s => s.value > 0);

   const mainTitle = stack.map((item) => {
      return item.titleValue === undefined ? `${Math.ceil(item.value)}% ${item.title}` : `${item.titleValue} ${item.title}`
   }).join(' ');

   return (
      <div className={mergeStyles({ backgroundColor: basecolor, width: width, height: height, verticalAlign: 'middle', display: "flex" }, style)} title={mainTitle}>
         {stack.map((item) => <span key={item.title!}
            onClick={item.onClick}
            className={item.stripes ? styles.stripes : undefined}
            style={{
               width: `${item.value}%`, height: '100%',
               backgroundColor: item.color,
               display: 'block',
               cursor: item.onClick ? 'pointer' : 'inherit',
               backgroundSize: `${height * 2}px ${height * 2}px`
            }} />)}
      </div>
   );
}

export const SessionStatusBar = (session: TestSessionResult, width: number, height: number): JSX.Element | undefined => {
   const sessionTotalCount = session.phaseSucceededCount + session.phaseFailedCount + session.phaseUnspecifiedCount;
   const metaFailedFactor = Math.ceil(session.phaseFailedCount / (sessionTotalCount || 1) * 20) / 20;
   const metaUnspecifiedFactor = Math.ceil(session.phaseUnspecifiedCount / (sessionTotalCount || 1) * 20) / 20;

   const bDisplayBar = (metaFailedFactor + metaUnspecifiedFactor) > 0 && (metaFailedFactor + metaUnspecifiedFactor) < 1;
   if (!bDisplayBar) return <div/>

   const statusColors = dashboard.getStatusColors();

   const stack: StatusBarStack[] = [
      {
          value: metaUnspecifiedFactor * 100,
          title: "Unspecified",
          color: statusColors.get(StatusColor.Unspecified)!,
          stripes: true
      },
      {
          value: metaFailedFactor * 100,
          title: "Failure",
          color: statusColors.get(StatusColor.Failure)!,
          stripes: true
      }
  ];

  return StatusBar(stack, width, height, statusColors.get(StatusColor.Success)!, { margin: '3px !important' });
}

export const StatusPie = (stack: StatusBarStack[], radius: number, basecolor?: string, style?: any): JSX.Element => {

   const width = radius * 2;
   const height = width;

   stack = stack.filter(s => s.value > 0);
   let offset = 0;
   const stackOffsets = stack.map(s => {
      const stepOffset = offset;
      offset += s.value;
      return stepOffset;
   });

   const mainTitle = stack.map((item) => {
      return item.titleValue === undefined ? `${Math.ceil(item.value)}% ${item.title}` : `${item.titleValue} ${item.title}`
   }).join(' ');

   return (
      <div className={mergeStyles({ width: width, height: height, verticalAlign: 'middle', display: "flex" }, style)} title={mainTitle}>
         <svg width={width} height={height} viewBox={`0 0 64 64`}>
            {stack.map((item, index) => <circle key={item.title!} r="25%" cx="50%" cy="50%" strokeWidth="50%" transform={`rotate(-90) translate(-64)`} fill="transparent"
                                    stroke={item.color}
                                    strokeDashoffset={`-${stackOffsets[index]}`}
                                    strokeDasharray={`${item.value} 100`}
                                    onClick={item.onClick} />)
            }
         </svg>
      </div>
   );
}

export const SessionStatusPie = (session: TestSessionResult, radius: number): JSX.Element | undefined => {
   const sessionTotalCount = session.phaseSucceededCount + session.phaseFailedCount + session.phaseUnspecifiedCount;
   const metaFailedFactor = Math.ceil(session.phaseFailedCount / (sessionTotalCount || 1) * 20) / 20;
   const metaUnspecifiedFactor = Math.ceil(session.phaseUnspecifiedCount / (sessionTotalCount || 1) * 20) / 20;

   const bDisplayBar = (metaFailedFactor + metaUnspecifiedFactor) > 0 && (metaFailedFactor + metaUnspecifiedFactor) < 1;
   if (!bDisplayBar) return <div/>

   const statusColors = dashboard.getStatusColors();

   const stack: StatusBarStack[] = [
      {
          value: metaUnspecifiedFactor * 100,
          title: "Unspecified",
          color: statusColors.get(StatusColor.Unspecified)!,
          stripes: true
      },
      {
          value: metaFailedFactor * 100,
          title: "Failure",
          color: statusColors.get(StatusColor.Failure)!,
          stripes: true
      },
      {
          value: (1 - (metaFailedFactor + metaUnspecifiedFactor)) * 100,
          title: "Passed",
          color: statusColors.get(StatusColor.Success)!
      }
  ];

  return StatusPie(stack, radius);
}
