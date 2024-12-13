import { Stack, Text } from "@fluentui/react";
import dashboard, { StatusColor } from "../../backend/Dashboard";

export const deviceHealthRateBar = (rate: number, width: number, height: number, text: string): JSX.Element => {
   const colors = dashboard.getStatusColors();
   return (
      <Stack verticalFill={true} verticalAlign="center" horizontal>
         <div style={{ width: width, height: height, verticalAlign: 'middle', marginRight: '3px' }}>
            <svg width={width} height={height}>
               <defs>
                  <clipPath id="cutout">
                     <rect x={0} y={0} width={width} height={height} rx={4} ry={4} />
                  </clipPath>
               </defs>
               <g clipPath="url(#cutout)">
                  <rect x={0} y={0} width={width} height={height} fill={colors.get(StatusColor.Success)} />
                  <rect x={0} y={0} width={Math.ceil(width * rate / 100)} height={height} fill={colors.get(StatusColor.Failure)} />
               </g>
            </svg>
         </div>
         <Text>{text}</Text>
      </Stack>
   );
}
